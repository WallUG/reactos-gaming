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
/*
 * 10.39: los experimentos diferidos (WvBlitExperiments, WvSegment0Experiment) quedan APAGADOS: el del
 * segmento 0 manda un paging buffer en memoria del sistema que la GPU no ve (cerca 0, canal muerto,
 * VRAM sucia). Todos los envios van con el buffer en el segmento 1 (apertura/VRAM).
 */
#ifndef WV_EXPERIMENTS
#define WV_EXPERIMENTS 0
#endif

#ifndef WV_B2_PRESENT
#define WV_B2_PRESENT 0
#endif
#if WV_B2_PRESENT
static VOID WvB2ReturnScanout(_In_ PVOID Context, _In_ PVOID hPrimary);
static VOID WvB2DriverBlitToVram(_In_ PVOID Context, _In_ PVOID hPrimary, _In_ ULONG Width, _In_ ULONG Height);
#endif

#include <pseh/pseh2.h>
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
/* 10.32: VA REAL de la apertura (PDE[34] del PDB, tabla 0xbd1000 en RAM): 0x1_1000_0000 + desplazamiento del segmento 1. */
#define WV_APERTURE_VA_BASE 0x110000000ull
static ULONG g_WvSrcUpper;   /* dword alto del OffsetIn de las copias de prueba (1 = origen en la apertura) */
static BOOLEAN g_WvExpDeferred;
static PULONG g_WvExpSrc;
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
static BOOLEAN g_WvGpuExperiment = TRUE;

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
/* Experimento de ventana: aplicar solo las PTE del driver, sin ejecutar su relleno. */
/*
 * Tamano que se pide al driver en el Fill de la sonda (antes 64 KB). Segun el
 * contrato observado del miniport WDDM 1.3 (Fill virtual) las PTE cubren
 * min(FillSize, TotalSize de la asignacion): la ventana la fija esto.
 */
#define WV_PROBE_VRAM_SIZE 0x400000
/* El experimento de ventana del 20-nov (ventanas propias) contamina la medicion de la asignacion: apagado. */
#ifndef WV_WINDOW_EXP
#define WV_WINDOW_EXP 0
#endif
static BOOLEAN g_WvTableOnly;
/*
 * 20-nov: NO interceptar la copia de la tabla. La CPU la sigue escribiendo por
 * PRAMIN (estado conocido) pero ademas el comando del driver (SET_DST_PHYS_MODE +
 * LaunchDma) se manda tambien a la GPU, con SU contexto y SU tabla.
 */
static BOOLEAN g_WvTablePassthru;

/*
 * Tabla de PTE del driver (192 bytes = 24 PTE de 128 KB en la fisica
 * 0x7FC270C0), guardada tal cual cuando se intercepta su copia, para volver a
 * aplicarla (los Fills de 64 KB y los comandos a mano la pisan).
 */
static UCHAR g_WvSavedPte[1024];
static ULONG g_WvSavedPteBytes;
static ULONGLONG g_WvSavedPteAddr;
static BOOLEAN g_WvRangeFull;
static PVOID g_WvPrimaryForExp;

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

    /* 10.33: lo que el driver anoto en su nvlog por ESTE envio (avisos, errores, DMA). */
    DxgkIntNvLogDelta(What);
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
/* La GPU escribe en la fisica 0x300000.. (variantes E/G del log 20-nov 01:53 y 04:34): se puede mover el scanout alli. */
static BOOLEAN g_WvGpuReachable;
/* Interruptor: FALSE = el scanout se queda en la fisica 0x0 (comportamiento anterior). */
/*
 * El swizzle de DxgkIntProbeVramBlit (tabla de 'Pair') se calibro con la
 * primaria en la fisica 0x0. La tabla usa los bits Y8/Y9 como bits 20/21 de
 * la direccion; con base 0x300000 esos bits cambian y los bloques con detalle
 * (iconos, barra de tareas) salen garabateados (foto del 20-nov 04:47), aunque
 * el fondo liso se vea bien. El blit es por CPU, asi que no necesita que la
 * GPU alcance la primaria: el scanout se queda en 0x0 (calibrado).
 * Para probar otra base, multiplo de 4 MB (bits 0-21 a cero): g_WvScanoutBase.
 */
static BOOLEAN g_WvMoveScanout = TRUE;
static BOOLEAN g_WvScanoutMapped;
static ULONG g_WvScanoutBase = 0x300000;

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
        W[N++] = 0x200381c0; W[N++] = Pattern; W[N++] = 0; W[N++] = 0x00030004;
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

/*
 * 20-nov (10.28): TLB INVALIDATE SUELTO, en un submit propio, entre la escritura de la PTE
 * por PRAMIN y la copia de prueba. Codigo fuente de NVIDIA (miniport WDDM 1.3,
 * 6940-6992, 7994-8030; clases cl906f.h / clb06f.h / clc06f.h). Cabecera de metodo:
 * 0x20000000 | count<<16 | subcanal<<13 | metodo/4 (subcanal 4 = copia).
 *   Variante 0 (clase 906F, pre-Maxwell; ES LA QUE USA EL DRIVER, la del Fill capturado):
 *     0x2001800b (MEM_OP_B, 0x2c) <- OPERATION 9 (MMU_TLB_INVALIDATE) <<27 | PDB_ALL(bit0) | GPC_ENABLE(bit1=0) = 0x48000001
 *   Variante 1 (clase B06F, Maxwell GM20x): 0x2002800c (MEM_OP_C 0x30, 2 args) <- 0x00000001, 0x48000000
 *   Variante 2 (clase C06F, Pascal+): 0x2004800a (MEM_OP_A 0x28, 4 args) <- 0, 0, 0x00000081 (PDB_ALL|PTE_ONLY), 0x48000000
 * El PDB_INFO/PDB_ADDR solo se usa con CAP_SUPPORT_INVALIDATETLB_BY_PDEONE (Volta+): no aplica.
 */
static
NTSTATUS
WvGpuTlbInvalidate(
    _In_ PVOID Context,
    _In_ ULONG Variant)
{
    PULONG W;
    ULONG N = 0;

    /* 10.28: el invalidate por REGISTROS (MMU_INVALIDATE 0x100CB8/0x100CBC, PDB 0x7FC29000) va siempre primero. */
    DxgkIntProbeMmuInvalidate(0x7FC29000);
    if (Variant >= 3)
        return STATUS_SUCCESS;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    W[N++] = 0x20018014; W[N++] = 0x00000000;                    /* SET_REFERENCE: espera a que la GPU este ociosa */
    if (Variant == 0)
    {
        W[N++] = 0x2001800b; W[N++] = 0x48000001;
    }
    else if (Variant == 1)
    {
        W[N++] = 0x2002800c; W[N++] = 0x00000001; W[N++] = 0x48000000;
    }
    else
    {
        W[N++] = 0x2004800a; W[N++] = 0; W[N++] = 0; W[N++] = 0x00000081; W[N++] = 0x48000000;
    }
    W[N++] = 0x20018014; W[N++] = 0x00000000;

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: TLB INVALIDATE variante %lu (%s), %lu palabras =====\n",
            Variant, Variant == 0 ? "906F" : Variant == 1 ? "B06F" : "C06F", N);
    WvDumpCmd("TLB invalidate", W, N);

    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, "TLB invalidate");
}

static BOOLEAN g_WvGpuCopyReady;
static BOOLEAN g_WvGpuFillPrimaryOk;

/*
 * Llama a BuildPagingBuffer desde el principio del buffer y manda lo que
 * escriba el miniport, repitiendo mientras pida mas pasadas.
 */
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
                ULONG GpuFrom = ~0UL;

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

                        if (g_WvPaging.SubmitSegment == WV_APERTURE_SEGMENT &&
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
                                if (Bytes <= 1024)
                                {
                                    ULONG d, Bad = 0;
                                    PULONG Src = (PULONG)(g_WvPaging.Buffer + Source);

                                    for (d = 0; d < Bytes / 4; d++)
                                        if (DxgkIntProbeVramRead1(Table + d * 4) != Src[d])
                                            Bad++;
                                    DPRINT1("DxgKrnl: wvidpn:   tabla del driver: %lu dwords escritos por PRAMIN, %lu distintos al releer\n",
                                            Bytes / 4, Bad);
                                    if (Bytes > g_WvSavedPteBytes)
                                    {
                                        RtlCopyMemory(g_WvSavedPte, Src, Bytes);
                                        g_WvSavedPteBytes = Bytes;
                                        g_WvSavedPteAddr = Table;
                                    }
                                }
                                if (!g_WvTablePassthru)
                                    Start = (Index + 16) * 4;
                                else
                                    DPRINT1("DxgKrnl: wvidpn:   PASSTHRU: la copia de la tabla tambien se manda a la GPU (comando del driver)\n");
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
                                    DPRINT1("DxgKrnl: wvidpn:   tabla en memoria del sistema, escrita: %08lx %08lx %08lx %08lx\n",
                                            Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                    MmUnmapIoSpace(Mapped, Bytes);
                                    if (!g_WvTablePassthru)
                                        Start = (Index + 16) * 4;
                                }
                            }
                        }
                    }
                }

                if (GpuFrom != ~0UL)
                    Start = GpuFrom;

                if (g_WvTableOnly)
                    DPRINT1("DxgKrnl: wvidpn:   solo tabla: el relleno del driver NO se envia\n");
                else if (Start < Used)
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


static VOID WvVramSet(_In_ ULONG Phys, _In_ ULONG Value, _In_ ULONG Words);

/* Vuelve a escribir por PRAMIN la tabla de PTE del driver guardada (192 bytes), y la relee. */
static
VOID
WvReapplyDriverTableQuiet(VOID)
{
    ULONG Words = g_WvSavedPteBytes / 4;

    if (Words)
        DxgkIntProbeVramWrite(g_WvSavedPteAddr, (PULONG)g_WvSavedPte, Words);
}

static
VOID
WvReapplyDriverTable(
    _In_ PCSTR What)
{
    ULONG d, Bad = 0, Words = g_WvSavedPteBytes / 4;
    PULONG Src = (PULONG)g_WvSavedPte;

    if (!Words)
    {
        DPRINT1("DxgKrnl: wvidpn: tabla del driver [%s]: no hay tabla guardada\n", What);
        return;
    }
    DxgkIntProbeVramWrite(g_WvSavedPteAddr, Src, Words);
    for (d = 0; d < Words; d++)
        if (DxgkIntProbeVramRead1(g_WvSavedPteAddr + d * 4) != Src[d])
            Bad++;
    DPRINT1("DxgKrnl: wvidpn: tabla del driver [%s]: %lu bytes reescritos en 0x%llx, %lu dwords distintos al releer\n",
            What, g_WvSavedPteBytes, g_WvSavedPteAddr, Bad);
    DxgkIntProbeVramDump("tabla reaplicada", g_WvSavedPteAddr, 4);
    DxgkIntProbeVramDump("tabla reaplicada (ultima PTE)", g_WvSavedPteAddr + g_WvSavedPteBytes - 16, 4);
}

/* Centinelas por todo el rango de 3 MB, para ver donde llega una escritura de la GPU. */
static const ULONG g_WvSentinelAddr[] = { 0x300000, 0x308000, 0x310000, 0x320000, 0x340000, 0x400000, 0x500000, 0x5FFFF0 };

static
VOID
WvSentinelSet(
    _In_ ULONG Value)
{
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(g_WvSentinelAddr); i++)
        WvVramSet(g_WvSentinelAddr[i], Value, 4);
}

static
ULONG
WvSentinelReport(
    _In_ ULONG Value,
    _In_ PCSTR What)
{
    ULONG i, Changed = 0;

    for (i = 0; i < RTL_NUMBER_OF(g_WvSentinelAddr); i++)
    {
        ULONG V = DxgkIntProbeVramRead1(g_WvSentinelAddr[i]);

        if (V != Value)
            Changed++;
        DPRINT1("DxgKrnl: wvidpn: centinela [%s] fisica 0x%08lx = %08lx (%s)\n", What, g_WvSentinelAddr[i], V,
                V == Value ? "SIN TOCAR" : "ESCRITA POR LA GPU");
    }
    return Changed;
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
    W[N++] = 0x20018100; W[N++] = g_WvSrcUpper;                  /* OFFSET_IN_UPPER */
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
} WV_DCOPY_VARIANT;

/* Informe seccion 15: A = patron/longitudes, B = destino fisico, C/D = bloques GOB de NVIDIA. */
static const WV_DCOPY_VARIANT g_WvDCopyVariants[] =
{
    { "A patron 00cc77cc, linea 256",       0x00CC77CC, 256, 256,  0x0606, FALSE, 0,      0      },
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
            W[k + 1] = g_WvSrcUpper; W[k + 2] = SrcVa; W[k + 3] = 0; W[k + 4] = DstVa;
            Hits++;
        }
        else if (W[k] == 0x20028106)     /* LineLengthIn, LineCount */
        {
            W[k + 1] = V->LineLen;
            W[k + 2] = 1;
        }
        else if (W[k] == 0x200381c0)     /* RemapConstA, ConstB, Components */
        {
            W[k + 1] = V->Pattern;
            W[k + 3] = Components;
        }
        else if (W[k] == 0x200281c4 || W[k] == 0x200281cb)   /* Dst/SrcWidth, Height */
        {
            W[k + 1] = V->Width;
            W[k + 2] = 1;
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

/* El Fill conocido (patron 00CC77CC en la fisica 0x300000): ve si el canal sigue vivo. */
static
ULONG
WvCanary(
    _In_ PVOID Context)
{
    ULONG V = 0x11111111;

    DxgkIntProbeVramWrite(0x300000, &V, 1);
    WvGpuReplayFill(Context, 0x50300000, 0x50300000, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "canario");
    return DxgkIntProbeVramRead1(0x300000);
}

static ULONG WvDriverFillExperiment(_In_ PVOID Context, _In_ PVOID hPrimary, _In_opt_ PVOID SubmitCtx, _In_ ULONG SubmitNode, _In_ PCSTR What);

/*
 * Devuelve el canal a la vida: si el canario no vale, reaplica la tabla
 * completa del driver (192 bytes) y manda el Fill del driver (que funciona);
 * vuelve a mirar el canario. TRUE = canal vivo.
 */
static
BOOLEAN
WvReviveChannel(
    _In_ PVOID Context,
    _In_ PCSTR What)
{
    ULONG Can = WvCanary(Context);

    if (Can == 0x00CC77CC)
        return TRUE;
    DPRINT1("DxgKrnl: wvidpn: [%s] canal muerto (canario %08lx): se reaplica la tabla y se manda el Fill del driver\n", What, Can);
    WvReapplyDriverTable(What);
    Can = WvCanary(Context);
    if (Can != 0x00CC77CC && g_WvPrimaryForExp)
    {
        ULONG Res = WvDriverFillExperiment(Context, g_WvPrimaryForExp, NULL, 0, "revivir con el Fill del driver");
        Can = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: [%s] Fill del driver -> 0x300000 = %08lx, canario %08lx\n", What, Res, Can);
    }
    DPRINT1("DxgKrnl: wvidpn: [%s] canal %s (canario %08lx)\n", What, Can == 0x00CC77CC ? "REVIVIDO" : "SIGUE MUERTO", Can);
    return Can == 0x00CC77CC;
}

/*
 * MEDICION DEL RANGO REAL DE VRAM MAPEADA POR LA GPU (log 20-nov 05:05: la
 * fisica 0x0 y 0x400000 NO estan mapeadas). Fill (patron 00cc77cc) a cada
 * direccion fisica, VA = fisica + 0x50000000, de una en una, con canario
 * antes y despues. Un Fill a una VA sin mapear mata el canal: en ese caso se
 * anota por donde iba y se para; para seguir en el arranque siguiente se
 * compila con -DWV_RANGE_START=<indice> (indice de la tabla, 0 = 0x300000).
 */
#ifndef WV_RANGE_START
#define WV_RANGE_START 0
#endif
/* La medicion con Fill de 128 lineas mata el canal en 0x318000: activa (una linea por direccion). */
#ifndef WV_RANGE_MEASURE
#define WV_RANGE_MEASURE 0
#endif

#if WV_RANGE_MEASURE
static
BOOLEAN
WvMeasureVramRange(
    _In_ PVOID Context,
    _In_ ULONG Count,
    _In_ PCSTR Tag)
{
    static const ULONG Addr[] = {
        0x300000, 0x308000, 0x310000, 0x318000, 0x320000, 0x328000, 0x330000, 0x340000,
        0x380000, 0x3C0000, 0x400000, 0x500000, 0x5F0000, 0x600000, 0x6F0000, 0x700000, 0x800000, 0x1000000, 0x2000000, 0x4000000 };
    ULONG Seen[RTL_NUMBER_OF(Addr)];
    UCHAR State[RTL_NUMBER_OF(Addr)];   /* 0 = no probada, 1 = mapeada, 2 = no mapeada, 3 = mato el canal */
    ULONG i, Can, Zero;
    BOOLEAN Alive = TRUE;

    RtlZeroMemory(Seen, sizeof(Seen));
    RtlZeroMemory(State, sizeof(State));

    Zero = DxgkIntProbeVramRead1(0x0);
    if (Count > RTL_NUMBER_OF(Addr))
        Count = RTL_NUMBER_OF(Addr);
    DPRINT1("DxgKrnl: wvidpn: ===== MEDICION DE RANGO VRAM [%s] (inicio en el indice %lu, %lu direcciones) =====\n",
            Tag, (ULONG)WV_RANGE_START, Count);
    DPRINT1("DxgKrnl: wvidpn: rango: antes de empezar, fisica 0x0 (CPU, PRAMIN) = %08lx\n", Zero);

    for (i = WV_RANGE_START; i < Count && Alive; i++)
    {
        ULONG Phys = Addr[i];

        /*
         * SIN canario (log 20-nov 05:33: el Fill de 32 KB del canario resetea
         * la PTE y contaminaba la medicion). Se reaplica la tabla del driver,
         * se pone el centinela por la CPU y se mira si el Fill lo cambia.
         */
        WvReapplyDriverTableQuiet();
        WvVramSet(Phys, 0x11111111, 16);
        WvGpuReplayFill(Context, 0x50000000 + Phys, 0x50000000 + Phys, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x1, "rango");
        Seen[i] = DxgkIntProbeVramRead1(Phys);
        Can = 0x00CC77CC;
        if (Seen[i] != 0x00CC77CC && Seen[i] != 0x11111111)
            Can = Seen[i];

        if (Can != 0x00CC77CC)
        {
            State[i] = 3;
            Alive = FALSE;
        }
        else
        {
            State[i] = 1;
        }
        if (Seen[i] == 0x11111111)
        {
            State[i] = 2;
            Alive = (WvCanary(Context) == 0x00CC77CC);
            WvReapplyDriverTableQuiet();
        }

        DPRINT1("DxgKrnl: wvidpn: rango [%lu] fisica 0x%08lx VA 0x%08lx: leido %08lx -> %s, canario despues %08lx\n",
                i, Phys, 0x50000000 + Phys, Seen[i],
                State[i] == 1 ? "MAPEADA" : (State[i] == 2 ? "NO mapeada" : "MATA EL CANAL"), Can);
    }

    DPRINT1("DxgKrnl: wvidpn: ===== TABLA DE RANGO VRAM (00cc77cc = mapeada; 11111111 = lo que puso la CPU) =====\n");
    DPRINT1("DxgKrnl: wvidpn: tabla: 0x00000000 = %08lx (Fill VA 0x50000000 del log 05:05: 11111111 = NO mapeada)\n", Zero);
    DPRINT1("DxgKrnl: wvidpn: tabla: 0x00400000 = 22222222 (Fill VA 0x50400000 del log 05:05: NO mapeada)\n");
    for (i = 0; i < Count; i++)
    {
        DPRINT1("DxgKrnl: wvidpn: tabla: 0x%08lx = %08lx  %s\n", Addr[i], Seen[i],
                State[i] == 0 ? (i < WV_RANGE_START ? "(saltada)" : "(no probada: canal muerto antes)") :
                (State[i] == 1 ? "MAPEADA" : (State[i] == 2 ? "no mapeada" : "MATO EL CANAL (siguiente arranque: -DWV_RANGE_START=siguiente)")));
    }
    {
        /* Rango completo = todas las direcciones hasta 0x5F0000 (indice 12) leidas como MAPEADA. */
        ULONG Full = 1;

        for (i = 0; i < 13 && i < Count; i++)
            if (State[i] != 1)
                Full = 0;
        if (Count >= 13 && Full)
        {
            g_WvRangeFull = TRUE;
            DPRINT1("DxgKrnl: wvidpn: *** [%s] LOS 3 MB (0x300000..0x5F0000) ESTAN MAPEADOS: la GPU ve el rango entero ***\n", Tag);
        }
        else
            DPRINT1("DxgKrnl: wvidpn: [%s] rango completo: NO (mapeadas hasta la primera que falla)\n", Tag);
    }
    DPRINT1("DxgKrnl: wvidpn: ===== FIN DE LA TABLA [%s] (canal %s) =====\n", Tag, Alive ? "vivo" : "muerto");
    return Alive;
}
#endif /* WV_RANGE_MEASURE */

/*
 * EXPERIMENTO DE LA VENTANA DE VA (20-nov). Lo medido: la PTE que el driver
 * escribe en 0x7FC270C0 (= 0x7FC27000 + 24*8) es 00003001 00000fe0: pagina de
 * 128 KB, VA 0x50300000 -> fisica 0x300000. El driver emite UNA PTE por cada
 * 128 KB del FillSize del Fill que se le pide, y el Fill que le pedimos es de
 * 64 KB. Hipotesis: la ventana la fija el FillSize/destino que pedimos, no el
 * driver. Aqui se le piden Fills mayores, se aplican SOLO sus PTE (sin
 * ejecutar el relleno) y se mide con Fills de UNA linea (el de 128 lineas con
 * pitch 0x1040 ocupa 532 KB: puede cruzar el final de la pagina y matar el
 * canal sin que la direccion inicial este fuera de la ventana).
 */
#if WV_WINDOW_EXP
static
VOID
WvBuildWindow(
    _In_ PVOID Context,
    _In_ ULONG Base,
    _In_ ULONG Size,
    _In_ PCSTR What)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;

    if (!g_WvPrimaryForExp)
        return;

    RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_FILL;
    Arg.Fill.hAllocation = g_WvPrimaryForExp;
    Arg.Fill.FillSize = Size;
    Arg.Fill.FillPattern = 0x00AA55AA;
    Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
    Arg.Fill.Destination.SegmentAddress = Base;

    DPRINT1("DxgKrnl: wvidpn: ===== VENTANA: el driver construye un Fill de 0x%lx bytes en la fisica 0x%lx (%s), solo tabla =====\n",
            Size, Base, What);
    g_WvTableOnly = TRUE;
    WvBuildAndSubmit(Context, &Arg, What);
    g_WvTableOnly = FALSE;
}

static
VOID
WvLineProbe(
    _In_ PVOID Context,
    _In_ ULONG Phys,
    _In_ PCSTR What)
{
    ULONG Saved[32], i, Seen, Can;

    for (i = 0; i < 32; i++)
        Saved[i] = DxgkIntProbeVramRead1(Phys + i * 4);
    WvVramSet(Phys, 0x11111111, 32);
    WvGpuReplayFill(Context, 0x50000000 + Phys, 0x50000000 + Phys, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x1, "linea");
    Seen = DxgkIntProbeVramRead1(Phys);
    Can = WvCanary(Context);
    for (i = 0; i < 32; i++)
        DxgkIntProbeVramWrite(Phys + i * 4, &Saved[i], 1);
    DPRINT1("DxgKrnl: wvidpn: VENTANA [%s] fisica 0x%08lx VA 0x%08lx, UNA linea: leido %08lx -> %s, canario despues %08lx\n",
            What, Phys, 0x50000000 + Phys, Seen,
            Seen == 0x00CC77CC ? "MAPEADA" : "no mapeada", Can);
}

static
VOID
WvWindowExperiment(
    _In_ PVOID Context)
{
    ULONG i;

    DPRINT1("DxgKrnl: wvidpn: ===== EXPERIMENTO DE LA VENTANA DE VA =====\n");
    for (i = 0; i < 4; i++)
        DxgkIntProbeVramDump("PTE antes (indice 24 + i)", 0x7FC27000 + (24 + i) * 8, 4);

    /* A: pantalla entera (3 MB = 24 PTE de 128 KB). Solo se registra el tamano de la copia de tabla. */
    WvBuildWindow(Context, 0, 0x300000, "ventana 3 MB en 0x0");
    DxgkIntProbeVramDump("PTE indice 0", 0x7FC27000, 4);
    DxgkIntProbeVramDump("PTE indice 23", 0x7FC27000 + 23 * 8, 4);

    /* B: ventana de 512 KB FUERA de la pantalla (0x400000), para medir sin tocar el escritorio. */
    WvBuildWindow(Context, 0x400000, 0x80000, "ventana 512 KB en 0x400000");
    DxgkIntProbeVramDump("PTE indice 32", 0x7FC27000 + 32 * 8, 4);
    DxgkIntProbeVramDump("PTE indice 35", 0x7FC27000 + 35 * 8, 4);

    if (WvCanary(Context) != 0x00CC77CC)
    {
        DPRINT1("DxgKrnl: wvidpn: VENTANA: el canal esta muerto antes de medir\n");
        return;
    }

    /* Primero lo seguro: dentro de la pagina conocida y en la nueva ventana. */
    WvLineProbe(Context, 0x300000, "conocida");
    WvLineProbe(Context, 0x400000, "nueva, 1a pagina");
    WvLineProbe(Context, 0x460000, "nueva, 4a pagina");
    /* Despues el que mataba el canal con 128 lineas (dentro de la pagina 0x300000..0x320000). */
    WvLineProbe(Context, 0x318000, "0x318000 con una linea");
    /* Y la pantalla: ultima fila (0x2FFF80), se restaura despues. */
    WvLineProbe(Context, 0x2FFF80, "pantalla, ultima fila");
    DPRINT1("DxgKrnl: wvidpn: ===== FIN DEL EXPERIMENTO DE LA VENTANA (canal %s) =====\n",
            WvCanary(Context) == 0x00CC77CC ? "vivo" : "muerto");
}

#endif /* WV_WINDOW_EXP */

/*
 * Log 20-nov 07:04: el volcado de la PDE[10] da la tabla grande en 0x7FC27000 (sin
 * cabecera: PTE 0..23 a cero, las 24 PTE de VRAM del driver son la 24..47 =
 * 0x7FC270C0..0x7FC2717F) y la PTE 48 esta en 0x7FC27180. El experimento viejo
 * escribia en g_WvSavedPteAddr + 48*8 = 0x7FC27240 = PTE 72 (VA 0x50900000) y leia
 * la VA 0x50600000 (PTE 48): nunca podia funcionar. Se vuelve a activar con la
 * ranura correcta.
 */
#ifndef WV_RAM_READ_EXP
#define WV_RAM_READ_EXP 1
#endif
/* Base de la tabla grande de la PDE[10] (VA 0x50000000, PTE de 128 KB) = direccion guardada - 24 PTE. */
#ifndef WV_PRIMARY_PROBE
#define WV_PRIMARY_PROBE 0
#endif
/*
 * PTE de 4 KB de la tabla PEQUENA de la PDE[10] (0x7FAA0000, en VRAM, 32768 entradas de 8 bytes):
 * indice = (VA - 0x50000000) >> 12. Para 0x50600000 el indice es 0x600 (no 0x6000: eso seria la VA
 * 0x56000000) y la direccion 0x7FAA0000 + 0x600*8 = 0x7FAA3000.
 */
#define WV_SMALL_PTE_ADDR(Va) (0x7FAA0000ull + ((ULONGLONG)((Va) - 0x50000000u) >> 12) * 8)
#define WV_PTE_SLOT_ADDR(Slot) (g_WvSavedPteAddr - 24 * 8 + (ULONGLONG)(Slot) * 8)
#if WV_RAM_READ_EXP
static BOOLEAN WvGpuReadRamExperiment(_In_ PVOID Context);
#endif

/*
 * 10.32: COPIA DE VERDAD, VRAM -> VRAM, con el remap DST_X = SRC_X (el "no copying" real).
 * Todo en VA ya mapeadas (0x50304000 -> 0x50308000). El comando va por canal sin tocar la tabla.
 * Launch: 0x686 (PITCH en el origen) / 0x206 (REMAP_ENABLE = FALSE) / 0x606 (el del Fill).
 * Components: 0x03136610 (SRC_X/SRC_Y, COMPONENT_SIZE=FOUR, NUM_SRC=TWO, NUM_DST=FOUR) o 0.
 * Formato = pipelineLinearTransfer de NVIDIA: OffsetIn/Out (4 palabras), PitchIn/Out, LineLength, LineCount.
 */
static
NTSTATUS
WvGpuNvVirtCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG LineLen,
    _In_ ULONG Pitch,
    _In_ ULONG Launch,
    _In_ ULONG Components,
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
    if (Components)
    {
        W[N++] = 0x200181c2; W[N++] = Components;                /* SET_REMAP_COMPONENTS */
    }
    W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;
    W[N++] = 0x20028104; W[N++] = Pitch; W[N++] = Pitch;          /* PITCH_IN / PITCH_OUT */
    W[N++] = 0x20028106; W[N++] = LineLen; W[N++] = 1;            /* LINE_LENGTH_IN / LINE_COUNT */
    W[N++] = 0x200180c0; W[N++] = Launch;

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;
    DPRINT1("DxgKrnl: wvidpn: ===== GPU: copia NV virtual %s: VA 0x%lx -> 0x%lx, linea %lu, pitch 0x%lx, launch %04lx, remap %08lx =====\n",
            What, SrcVa, DstVa, LineLen, Pitch, Launch, Components);
    WvDumpCmd(What, W, N);
    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}

/*
 * Se ejecuta el ULTIMO (tras todos los demas experimentos): si cuelga el motor, se dice y se para.
 * Canario antes y despues de cada variante; centinela de origen 33333333 en 0x304000, destino 22222222 en 0x308000.
 */
static
VOID
WvRemapRetry(
    _In_ PVOID Context)
{
    static const struct { PCSTR Name; BOOLEAN NvCmd; ULONG Launch; ULONG Comps; ULONG Len; ULONG Pitch; } V[] = {
        { "Fill del driver + remap SRC_X 0x03136610, launch 0606", FALSE, 0x0606, 0x03136610, 16,  0x40 },
        { "Fill del driver + remap SRC_X 0x00030000, launch 0606", FALSE, 0x0606, 0x00030000, 32,  0x40 },
        { "NVIDIA lineal, remap 0x03136610, launch 0686 (pitch en origen)", TRUE, 0x0686, 0x03136610, 16, 0x40 },
        { "NVIDIA lineal, sin remap, launch 0206 (REMAP_ENABLE=FALSE)",     TRUE, 0x0206, 0,          0x40, 0x40 },
        { "NVIDIA lineal, sin remap, launch 0686",                          TRUE, 0x0686, 0,          0x40, 0x40 },
    };
    ULONG i;
    BOOLEAN Won = FALSE;

    DPRINT1("DxgKrnl: wvidpn: ===== 10.32 REMAP DST_X=SRC_X (copia de verdad, el ultimo experimento) =====\n");
    for (i = 0; i < RTL_NUMBER_OF(V) && !Won; i++)
    {
        ULONG Pre, Res, Can;

        Pre = WvCanary(Context);
        if (Pre != 0x00CC77CC && !WvReviveChannel(Context, "antes del remap"))
        {
            DPRINT1("DxgKrnl: wvidpn: *** REMAP: el canal no vive antes de la variante %lu: se para ***\n", i);
            return;
        }
        WvVramSet(0x304000, 0x33333333, 32);
        WvVramSet(0x308000, 0x22222222, 32);
        if (!V[i].NvCmd)
        {
            WV_DCOPY_VARIANT Dv;

            Dv.Name = V[i].Name; Dv.Pattern = 0; Dv.LineLen = V[i].Len; Dv.Width = V[i].Len;
            Dv.Launch = V[i].Launch; Dv.DstPhys = FALSE; Dv.SrcBlk = 0; Dv.DstBlk = 0;
            WvGpuDriverCopy(Context, 0x50304000, 0x50308000, V[i].Comps, &Dv, "remap SRC_X con el Fill del driver");
        }
        else
            WvGpuNvVirtCopy(Context, 0x50304000, 0x50308000, V[i].Len, V[i].Pitch, V[i].Launch, V[i].Comps, "remap NVIDIA");
        Res = DxgkIntProbeVramRead1(0x308000);
        Can = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: REMAP [%s]: destino 0x308000 = %08lx (33333333 = COPIA REAL, 22222222 = nada), canario antes %08lx despues %08lx\n",
                V[i].Name, Res, Pre, Can);
        if (Res == 0x33333333)
        {
            Won = TRUE;
            g_WvGpuCopyReady = TRUE;
            DPRINT1("DxgKrnl: wvidpn: *** HITO: LA GPU COPIA DE VERDAD (lee el origen) con [%s] ***\n", V[i].Name);
        }
        if (Can != 0x00CC77CC && !WvReviveChannel(Context, "tras el remap"))
        {
            DPRINT1("DxgKrnl: wvidpn: *** REMAP [%s] CUELGA EL MOTOR y no revive: se para este experimento ***\n", V[i].Name);
            return;
        }
    }
    DPRINT1("DxgKrnl: wvidpn: ===== FIN REMAP: %s =====\n", Won ? "LA COPIA REAL FUNCIONA" : "ninguna variante copia (el destino no recibe el origen)");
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
    DPRINT1("DxgKrnl: wvidpn: CANARIO inicial: %08lx (esperado 00cc77cc)\n", C[0]);

    /*
     * LA LECTURA DE RAM VA LA PRIMERA, con el canal vivo (log 20-nov 06:35: una
     * vez muerto el canal no revive). Todo lo que pueda matarlo va despues.
     */
    /* Via 3: PDB y PDE de los canales (solo lectura), con el canal vivo. */
    DxgkIntProbeChannelDump();

#if WV_RAM_READ_EXP
    if (C[0] == 0x00CC77CC && !WvGpuReadRamExperiment(Context))
    {
        DPRINT1("DxgKrnl: wvidpn: el canal murio en la LECTURA DE RAM y no revive: se paran los experimentos\n");
        return;
    }
#endif

    /* Medicion del rango mapeado antes de nada: si mata el canal, se acaba aqui. */
    if (C[0] == 0x00CC77CC)
    {
#if WV_WINDOW_EXP
        WvWindowExperiment(Context);
#endif
#if WV_RANGE_MEASURE
        /* Se vuelve a aplicar la tabla del driver (el Fill de 64 KB y los comandos a mano la pisan). */
        WvReapplyDriverTable("antes de la medicion final");
        /* 13 direcciones: hasta 0x5F0000. 0x600000 mata el canal y ya no aporta nada. */
        if (!WvMeasureVramRange(Context, 13, "tabla reaplicada"))
            return;
        if (g_WvRangeFull)
            DPRINT1("DxgKrnl: wvidpn: ===== HITO: con la tabla del driver reaplicada la GPU ve los 3 MB; siguen las copias de la apertura =====\n");
#endif
        if (WvCanary(Context) != 0x00CC77CC)
            return;
    }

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
     * (G, Launch 0x2606, se quito: mata el canal, log 20-nov.)
     * Canario al principio y Fill del driver entre variantes para revivir el canal.
     */
    {
        static const struct { PCSTR Name; ULONG In, Out, Launch; } EFG[2] = {
            { "E (solo OffsetOut=0x50308000)", 0x50300000, 0x50308000, 0x606 },
            { "F (solo OffsetIn=0x50308000)",  0x50308000, 0x50300000, 0x606 },
        };
        ULONG e;

        for (e = 0; e < 2; e++)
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
            if (Can != 0x00CC77CC && !WvReviveChannel(Context, "tras una variante EFG"))
            {
                DPRINT1("DxgKrnl: wvidpn: *** LA VARIANTE %s MATA EL CANAL y no revive: se paran los experimentos ***\n", EFG[e].Name);
                return;
            }
            if (Res == 0x00CC77CC)
            {
                DPRINT1("DxgKrnl: wvidpn: *** VARIANTE %s ESCRIBE EN 0x308000 ***\n", EFG[e].Name);
                /* F no cuenta: tambien escribio en 0x300000 (ambigua). E es limpia. */
                if (e != 1 && Can2 == 0x11111111)
                    g_WvGpuReachable = TRUE;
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
            }
            else if (Can != 0x00CC77CC)
            {
                DPRINT1("DxgKrnl: wvidpn: la variante %s (componentes %08lx) mata el canal\n", V->Name, Comps[ci]);
                if (!WvReviveChannel(Context, "tras una copia del Fill del driver"))
                {
                    DPRINT1("DxgKrnl: wvidpn: *** LA VARIANTE %s (componentes %08lx) MATA EL CANAL y no revive: se paran los experimentos ***\n",
                            V->Name, Comps[ci]);
                    return;
                }
            }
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
            if (g_WvShadowAlloc)
            {
                g_WvSrcUpper = (ULONG)((WV_APERTURE_VA_BASE + g_WvShadowAddress) >> 32);
                WvGpuDriverCopy(Context, (ULONG)(WV_APERTURE_VA_BASE + g_WvShadowAddress), 0x50308000, Won, WonV, "copia de la sombra (Fill del driver)");
                g_WvSrcUpper = 0;
            }
            DPRINT1("DxgKrnl: wvidpn: COPIA DE LA SOMBRA (VA 0x810000) con el comando del driver: destino %08lx (copia = 00123456, nada = 22222222)\n",
                    DxgkIntProbeVramRead1(0x308000));
            WvCanary(Context);
        }
    }

    for (k = 0; k < 5; k++)
    {
        ULONG Res, Can, Pre;

        Pre = WvCanary(Context);
        if (Pre != 0x00CC77CC)
            Pre = WvCanary(Context);     /* segundo intento de revivir */
        WvVramSet(0x308000, 0x22222222, 16);
        WvGpuNvLinearCopy(Context, 0x50300000, 0x308000, 1024, k, "copia NVIDIA");
        Res = DxgkIntProbeVramRead1(0x308000);
        Can = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: COPIA NVIDIA variante %lu: canario previo %08lx, destino fisico 0x308000 = %08lx (copia = 00cc77cc, nada = 22222222), canario despues %08lx\n",
                k, Pre, Res, Can);
        if (Can != 0x00CC77CC && !WvReviveChannel(Context, "tras una copia NVIDIA"))
        {
            DPRINT1("DxgKrnl: wvidpn: *** LA COPIA NVIDIA variante %lu MATA EL CANAL y no revive: se paran los experimentos ***\n", k);
            return;
        }
        if (Res == 0x00CC77CC)
        {
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU COPIA con el comando de NVIDIA (variante %lu) ***\n", k);
            g_WvGpuCopyReady = TRUE;
            g_WvNvCopyVariant = k;
            break;
        }
        if (Can != 0x00CC77CC)
            DPRINT1("DxgKrnl: wvidpn: la variante %lu mata el canal (se sigue con la siguiente)\n", k);
    }

    /* Es la primaria (fisica 0x0) alcanzable por la GPU? Fill a la VA 0x50000000. */
#if WV_PRIMARY_PROBE
    {
        ULONG P;

        WvVramSet(0x0, 0x11111111, 16);
        WvGpuReplayFill(Context, 0x50000000, 0x50000000, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "primaria");
        P = DxgkIntProbeVramRead1(0x0);
        DPRINT1("DxgKrnl: wvidpn: PRIMARIA FISICA 0x0 via Fill VA 0x50000000: %08lx (00cc77cc = MAPEADA, 11111111 = NO mapeada: hay que mover el scanout al rango 0x300000)\n", P);
        WvCanary(Context);
    }
#else
    /* Log 20-nov 07:04: la PTE 0 de la PDE[10] (VA 0x50000000) esta a CERO: el Fill alli provoca un fallo de pagina y MATA el canal. Omitido. */
    DPRINT1("DxgKrnl: wvidpn: PRIMARIA via Fill VA 0x50000000 omitida (PTE 0 sin mapear: mata el canal)\n");
#endif

    if (g_WvGpuCopyReady)
    {
        /* Origen = la sombra/apertura (VA 0x810000) -> fisica 0x308000. */
        if (g_WvShadow)
            g_WvShadow[0] = 0x00123456;
        WvVramSet(0x308000, 0x22222222, 16);
        if (g_WvShadowAlloc)
        {
            g_WvSrcUpper = (ULONG)((WV_APERTURE_VA_BASE + g_WvShadowAddress) >> 32);
            WvGpuNvLinearCopy(Context, (ULONG)(WV_APERTURE_VA_BASE + g_WvShadowAddress), 0x308000, 1024, g_WvNvCopyVariant, "copia NVIDIA sombra");
            g_WvSrcUpper = 0;
        }
        DPRINT1("DxgKrnl: wvidpn: COPIA NVIDIA DE LA SOMBRA (VA 0x810000): destino %08lx (copia = 00123456, nada = 22222222)\n",
                DxgkIntProbeVramRead1(0x308000));
        WvCanary(Context);
    }

    /*
     * PASO 1: copia dentro del rango mapeado (0x300000-0x310000).
     * Origen fisica 0x300000, destino fisica 0x308000.
     */
    for (k = 0; k < 3; k++)
    {
        static const ULONG Order[3] = { 0, 2, 1 };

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
    for (k = 0; k < 6; k++)
    {
        static const ULONG Order[3] = { 0, 2, 1 };
        ULONG Src = (k < 3) ? ApSrc : 0x810000;

        Mode = Order[k % 3];
        WvVramSet(0x300000, 0x22222222, 16);
        WvGpuRawCopy(Context, Src, 0x50300000, Mode, "copia apertura->0x300000");
        R[3 + (k % 3)] = DxgkIntProbeVramRead1(0x300000);
        C[4 + (k % 3)] = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: COPIA DE LA APERTURA A 0x300000: modo %lu (origen VA 0x%lx) -> %08lx [%s]\n",
                Mode, Src, R[3 + (k % 3)], Names[Mode]);
        if (R[3 + (k % 3)] == 0x00123456)
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU LEE LA APERTURA (VA 0x%lx, modo %lu) ***\n", Src, Mode);
        if (C[4 + (k % 3)] != 0x00CC77CC)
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

    /* 10.32: el remap DST_X=SRC_X va el ULTIMO. */
    WvRemapRetry(Context);
}


/*
 * EXPERIMENTO (20-nov): LA GPU LEE LA RAM. Un bloque contiguo de 128 KB de
 * memoria del sistema con un valor puesto por la CPU; se escribe una PTE de
 * 128 KB (la 48, VA 0x50600000, justo tras las 24 del driver) apuntando a el
 * con distintas variantes de bits de apertura, y la GPU copia de esa VA al
 * destino 0x50300000 (VRAM, centinela previo 11111111). Si el destino cambia
 * a 5A5A5A5A, la GPU ha leido la RAM. Tras cada variante se reaplica la
 * tabla y se revive el canal con el canario.
 */
static BOOLEAN g_WvGpuReadsRam;

/*
 * Formato de PTE (fermi/gf100/dev_mmu.h, confirmado por la tabla de RAM que
 * escribe el driver, "0009e761 00000007"):
 *   DWORD 0: bit0 VALID, bit1 PRIVILEGE, bit2 READ_ONLY, bit3 ENCRYPTED,
 *            bits 31:4 = direccion >> 12
 *   DWORD 1: bit0 VOL, bits 2:1 APERTURE (0 VRAM, 2 sistema coherente,
 *            3 sistema no coherente), bit3 LOCK, bits 11:4 KIND
 * El experimento viejo ponia la apertura en el DWORD 0 (bits PRIVILEGE y
 * READ_ONLY): formato equivocado. 0xFE0 es el KIND de la PTE de VRAM del driver.
 */
#if WV_RAM_READ_EXP
/*
 * 10.31 CONTROL CON ORIGEN Y DESTINO EN LA MISMA TABLA. Escribe PTE de VRAM en SrcPte (-> VRAM 0x340000,
 * 33333333) y DstPte (-> VRAM 0x360000, 11111111) y copia SrcVa -> DstVa. Devuelve lo que lee el
 * destino por PRAMIN. Kind: 0xFE (GENERIC_16BX2, como la ventana del driver) o 0 (PITCH).
 */
static
ULONG
WvSameTableControl(
    _In_ PVOID Context,
    _In_ PCSTR What,
    _In_ ULONGLONG SrcPte,
    _In_ ULONGLONG DstPte,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG Kind)
{
    ULONG Src[2], Dst[2], Zero[2] = { 0, 0 }, Seen = 0, Try;

    WvReapplyDriverTableQuiet();
    Src[0] = (0x340000 >> 12 << 4) | 1;  Src[1] = Kind << 4;
    Dst[0] = (0x360000 >> 12 << 4) | 1;  Dst[1] = Kind << 4;
    WvVramSet(0x340000, 0x33333333, 16);
    DxgkIntProbeVramWrite(SrcPte, Src, 2);
    DxgkIntProbeVramWrite(DstPte, Dst, 2);
    DxgkIntProbeVramDump("PTE origen", SrcPte, 4);
    DxgkIntProbeVramDump("PTE destino", DstPte, 4);
    for (Try = 0; Try < 3 && Seen != 0x33333333; Try++)
    {
        WvGpuTlbInvalidate(Context, Try == 0 ? 3 : Try == 1 ? 0 : 1);
        WvVramSet(0x360000, 0x11111111, 16);
        WvGpuReplayFillEx(Context, SrcVa, DstVa, 0, FALSE, 0x1040, 0x80, 0x1, 0x606, What);
        Seen = DxgkIntProbeVramRead1(0x360000);
        DPRINT1("DxgKrnl: wvidpn: CONTROL MISMA TABLA [%s] kind 0x%lx intento %lu: VA 0x%08lx -> 0x%08lx, PTE@0x%llx/0x%llx, destino VRAM 0x360000 = %08lx (33333333 = FUNCIONA, 11111111 = nada)\n",
                What, Kind, Try, SrcVa, DstVa, SrcPte, DstPte, Seen);
        if (Seen != 0x33333333)
        {
            DxgkIntProbeMmuFaultDump(What);
            if (WvCanary(Context) != 0x00CC77CC && !WvReviveChannel(Context, What))
                break;
        }
    }
    DxgkIntProbeVramWrite(SrcPte, Zero, 2);
    DxgkIntProbeVramWrite(DstPte, Zero, 2);
    WvReapplyDriverTableQuiet();
    return Seen;
}

static
BOOLEAN
WvGpuReadRamExperiment(
    _In_ PVOID Context)
{
    static const struct { ULONG Hi; PCSTR Name; } V[] = {
        { 0x00000007, "VOL + apertura 3 (no coherente), kind 0 (como la tabla de RAM del driver)" },
        { 0x00000005, "VOL + apertura 2 (coherente), kind 0" },
        { 0x00000006, "apertura 3 sin VOL, kind 0" },
        { 0x00000FE7, "VOL + apertura 3, kind 0xFE (como la PTE de VRAM)" },
        { 0x00000FE5, "VOL + apertura 2, kind 0xFE" },
    };
    PHYSICAL_ADDRESS Low, High, Skip;
    PUCHAR RamRaw;
    PULONG Ram;
    ULONGLONG Phys;
    ULONG v, k;
    BOOLEAN Alive = TRUE;

    if (!g_WvSavedPteBytes || g_WvSavedPteAddr != 0x7FC270C0)
    {
        DPRINT1("DxgKrnl: wvidpn: LECTURA DE RAM omitida: no se guardo la tabla del driver (o no esta en 0x7FC270C0: %llx)\n", g_WvSavedPteAddr);
        return TRUE;
    }
    if (!WvReviveChannel(Context, "antes de la lectura de RAM"))
    {
        DPRINT1("DxgKrnl: wvidpn: LECTURA DE RAM omitida: el canal no revive\n");
        return FALSE;
    }

    /* La PTE es de 128 KB: el bloque tiene que estar alineado a 128 KB. */
    Low.QuadPart = 0; High.QuadPart = 0xFFFFFFFFull; Skip.QuadPart = 0;
    RamRaw = MmAllocateContiguousMemorySpecifyCache(0x40000, Low, High, Skip, MmNonCached);
    if (!RamRaw)
    {
        DPRINT1("DxgKrnl: wvidpn: LECTURA DE RAM omitida: no hay 256 KB contiguos\n");
        return TRUE;
    }
    Phys = MmGetPhysicalAddress(RamRaw).QuadPart;
    Ram = (PULONG)RamRaw;
    if (Phys & 0x1FFFF)
    {
        ULONG Adj = 0x20000 - (ULONG)(Phys & 0x1FFFF);
        Ram = (PULONG)(RamRaw + Adj);
        Phys += Adj;
    }
    for (k = 0; k < 0x20000 / 4; k++)
        Ram[k] = 0x5A5A5A5A;

    DPRINT1("DxgKrnl: wvidpn: ===== EXPERIMENTO: LA GPU LEE LA RAM (bloque de 128 KB en la fisica 0x%llx) =====\n", Phys);
    /*
     * CONTROL: una PTE de VRAM (kind 0xFE) en la MISMA ranura 48. Si la GPU copia
     * 33333333 desde la VA 0x50600000, la ranura vale y lo que falla es el tipo de
     * pagina de la RAM. Destino 0x308000 (VA 0x50308000): el canario 0x300000 no se toca.
     */
    {
        ULONG Pte[2], Seen;

        WvReapplyDriverTableQuiet();
        Pte[0] = (0x340000 >> 12 << 4) | 1;
        Pte[1] = 0x00000FE0;
        WvVramSet(0x340000, 0x33333333, 16);
        DxgkIntProbeVramWrite(WV_PTE_SLOT_ADDR(48), Pte, 2);
        DxgkIntProbeVramDump("PTE 48 (control VRAM)", WV_PTE_SLOT_ADDR(48), 4);
        /*
         * 10.28: tras escribir la PTE, el TLB invalidate va en un submit PROPIO y se espera a
         * que acabe; luego la copia. Intentos: 0) invalidate 906F + copia, 1) la copia otra vez
         * (descarta un TLB lleno por el primer intento), 2) invalidate B06F, 3) invalidate C06F.
         * Se para en cuanto 0x308000 vale 33333333.
         */
        Seen = 0;
        {
            ULONG Try;

            for (Try = 0; Try < 5 && Seen != 0x33333333; Try++)
            {
                /* 0) solo registros, 1) registros + 906F, 2) copia repetida, 3) + B06F, 4) + C06F */
                if (Try != 2)
                    WvGpuTlbInvalidate(Context, Try == 0 ? 3 : Try == 1 ? 0 : Try - 2);
                WvVramSet(0x308000, 0x11111111, 16);
                WvGpuReplayFillEx(Context, 0x50600000, 0x50308000, 0, FALSE, 0x1040, 0x80, 0x1, 0x606, "control VRAM ranura 48");
                Seen = DxgkIntProbeVramRead1(0x308000);
                DPRINT1("DxgKrnl: wvidpn: CONTROL RANURA 48, intento %lu (%s): destino 0x308000 = %08lx\n", Try,
                        Try == 0 ? "invalidate por registros + copia" : Try == 1 ? "registros + 906F + copia" : Try == 2 ? "copia repetida" : Try == 3 ? "registros + B06F + copia" : "registros + C06F + copia", Seen);
                if (Seen != 0x33333333 && WvCanary(Context) != 0x00CC77CC &&
                    !WvReviveChannel(Context, "tras un intento del control de la ranura 48"))
                {
                    DPRINT1("DxgKrnl: wvidpn: *** el intento %lu del control mata el canal y no revive ***\n", Try);
                    break;
                }
            }
        }
        DPRINT1("DxgKrnl: wvidpn: CONTROL RANURA 48 con VRAM (0x340000): PTE %08lx %08lx, destino 0x308000 = %08lx (33333333 = LA RANURA 48 FUNCIONA, 11111111 = nada)\n",
                Pte[0], Pte[1], Seen);
        if (Seen == 0x33333333)
            DPRINT1("DxgKrnl: wvidpn: *** HITO: la PTE 48 (0x7FC27180) escrita por PRAMIN es leida por la GPU ***\n");
        WvReapplyDriverTableQuiet();
        if (!WvReviveChannel(Context, "tras el control de la ranura 48"))
        {
            DPRINT1("DxgKrnl: wvidpn: *** EL CONTROL DE LA RANURA 48 MATA EL CANAL y no revive ***\n");
            Alive = FALSE;
        }
    }

    /*
     * 10.31: DOS CONTROLES, cada uno con origen y destino en la MISMA tabla.
     * (a) tabla GRANDE, ranuras libres 23 (origen, VA 0x502E0000) y 22 (destino, VA 0x502C0000).
     *     La PTE grande cubre 128 KB (0x20000), no 124 KB: el 0xFE0 es el KIND, no un tamano.
     * (b) tabla PEQUENA de la PDE[10], PTE 0x600 (VA 0x50600000) y 0x601 (0x50601000), con la ranura
     *     grande 48 a cero para que la GPU no tenga otra opcion.
     * Se prueba kind 0xFE y kind 0 en cada una.
     */
    if (Alive)
    {
        static const ULONG Kinds[2] = { 0xFE, 0x00 };
        ULONG k, R;
        ULONG Zero[2] = { 0, 0 };

        for (k = 0; Alive && k < 2; k++)
        {
            R = WvSameTableControl(Context, "tabla grande", WV_PTE_SLOT_ADDR(23), WV_PTE_SLOT_ADDR(22),
                                   0x502E0000, 0x502C0000, Kinds[k]);
            DPRINT1("DxgKrnl: wvidpn: RESULTADO tabla GRANDE kind 0x%lx: %08lx %s\n", Kinds[k], R,
                    R == 0x33333333 ? "*** FUNCIONA ***" : "no copia");
            if (!WvReviveChannel(Context, "tras el control de la tabla grande"))
                Alive = FALSE;
        }
        for (k = 0; Alive && k < 2; k++)
        {
            DxgkIntProbeVramWrite(WV_PTE_SLOT_ADDR(48), Zero, 2);
            R = WvSameTableControl(Context, "tabla pequena", WV_SMALL_PTE_ADDR(0x50600000), WV_SMALL_PTE_ADDR(0x50601000),
                                   0x50600000, 0x50601000, Kinds[k]);
            DPRINT1("DxgKrnl: wvidpn: RESULTADO tabla PEQUENA kind 0x%lx: %08lx %s\n", Kinds[k], R,
                    R == 0x33333333 ? "*** FUNCIONA ***" : "no copia");
            if (!WvReviveChannel(Context, "tras el control de la tabla pequena"))
                Alive = FALSE;
        }
    }

    /*
     * 10.28: las variantes se prueban dos veces. Modo 0: PTE grande (128 KB) en la ranura 48 de
     * la tabla grande (0x7FC27180). Modo 1: la ranura 48 grande a cero y PTE de 4 KB en la tabla
     * PEQUENA de la PDE[10] (0x7FAA0000 + indice 0x600 * 8 = 0x7FAA3000): VA 0x50600000.
     */
    for (v = 0; Alive && v < 2 * RTL_NUMBER_OF(V) && !g_WvGpuReadsRam; v++)
    {
        ULONG Pte[2], Seen;
        ULONG Mode = v / RTL_NUMBER_OF(V);
        PCSTR VName = V[v % RTL_NUMBER_OF(V)].Name;

        WvReapplyDriverTableQuiet();
        Pte[0] = (ULONG)((Phys >> 12) << 4) | 1;
        Pte[1] = V[v % RTL_NUMBER_OF(V)].Hi;
        if (Mode == 0)
        {
            DxgkIntProbeVramWrite(WV_PTE_SLOT_ADDR(48), Pte, 2);   /* PTE 48 = VA 0x50600000 = 0x7FC27180 */
        }
        else
        {
            ULONG Zero[2] = { 0, 0 };

            DxgkIntProbeVramWrite(WV_PTE_SLOT_ADDR(48), Zero, 2);
            DxgkIntProbeVramWrite(WV_SMALL_PTE_ADDR(0x50600000), Pte, 2);
            DxgkIntProbeVramDump("PTE pequena 0x600 (0x7FAA3000)", WV_SMALL_PTE_ADDR(0x50600000), 4);
        }

        WvGpuTlbInvalidate(Context, 0);   /* 10.28: invalidate propio tras escribir la PTE */
        WvVramSet(0x308000, 0x11111111, 16);
        WvGpuReplayFillEx(Context, 0x50600000, 0x50308000, 0, FALSE, 0x1040, 0x80, 0x1, 0x606, "lectura de RAM");
        Seen = DxgkIntProbeVramRead1(0x308000);
        if (Seen != 0x5A5A5A5A && v == 0)
            DxgkIntProbeMmuFaultDump("lectura de RAM, primera variante");
        DPRINT1("DxgKrnl: wvidpn: LECTURA DE RAM [%s, %s] PTE %08lx %08lx: destino 0x308000 = %08lx (5a5a5a5a = LA GPU LEE LA RAM, 11111111 = nada); RAM[0] = %08lx\n",
                Mode ? "tabla PEQUENA 4 KB" : "tabla grande", VName, Pte[0], Pte[1], Seen, Ram[0]);
        if (Seen == 0x5A5A5A5A)
        {
            g_WvGpuReadsRam = TRUE;
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU LEE LA RAM con la variante %s (modo %lu) ***\n", VName, Mode);
        }
        WvReapplyDriverTableQuiet();
        if (!WvReviveChannel(Context, "tras una variante de lectura de RAM"))
        {
            DPRINT1("DxgKrnl: wvidpn: *** LA VARIANTE %lu (%s) MATA EL CANAL y no revive: se para ***\n", v, VName);
            Alive = FALSE;
            break;
        }
    }
    /* La ranura 48 se deja a cero otra vez. */
    {
        ULONG Zero[2] = { 0, 0 };
        DxgkIntProbeVramWrite(WV_PTE_SLOT_ADDR(48), Zero, 2);
        DxgkIntProbeVramWrite(WV_SMALL_PTE_ADDR(0x50600000), Zero, 2);
    }
    if (!g_WvGpuReadsRam)
        DPRINT1("DxgKrnl: wvidpn: LECTURA DE RAM: la GPU NO lee la RAM con estas variantes: PLAN B = la CPU copia la sombra a la VRAM (PRAMIN) y el scanout esta en 0x%lx\n",
                g_WvScanoutBase);
    WvReapplyDriverTable("tras la lectura de RAM");
    MmFreeContiguousMemory(RamRaw);
    DPRINT1("DxgKrnl: wvidpn: ===== FIN LECTURA DE RAM (canal %s) =====\n", Alive ? "vivo" : "muerto");
    return Alive;
}

#endif

/*
 * 20-nov: PRESENTACION DIRECTA POR GPU, "como en Windows". Sin lectura de RAM
 * artificial y sin reescribir PTE: la sombra se mapea en la apertura con el
 * mapeo del driver (BuildPagingBuffer, MAP_APERTURE_SEGMENT; su tabla la
 * escribe la CPU por PRAMIN tal cual, y con WV_TABLE_PASSTHRU tambien la
 * ejecuta la GPU) y la GPU copia sombra (VA de la apertura 0x810000..) -> VRAM
 * 0x300000 (VA 0x50300000..), que es donde apunta el scanout. Cada pasada
 * mira por PRAMIN si lo que hay en la VRAM es la sombra. Si tras
 * WV_GPU_DIRECT_PASSES pasadas no coincide, se apaga y vuelve el blit por CPU.
 */
#ifndef WV_GPU_DIRECT
#define WV_GPU_DIRECT 1
#endif
#ifndef WV_GPU_DIRECT_PASSES
#define WV_GPU_DIRECT_PASSES 150
#endif
#ifndef WV_TABLE_PASSTHRU
#define WV_TABLE_PASSTHRU 0   /* 10.35: el passthru MATA el canal (log 20-nov 09:26) */
#endif

static BOOLEAN g_WvDirectActive;
static BOOLEAN g_WvDirectOk;
static ULONG g_WvDirectSrcVa;
static ULONG g_WvDirectCopies;

static
BOOLEAN
WvGpuDirectSetup(
    _In_ PVOID Context,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    ULONG Bytes = Width * Height * 4;
    PMDL Mdl;
    NTSTATUS Status;
    ULONG Can;

    (void)g_WvRangeFull;
    (void)g_WvGpuReadsRam;
    if (!g_WvShadow || !g_WvPaging.hContext || !g_WvPaging.Mdl)
        return FALSE;
    Mdl = IoAllocateMdl(g_WvShadow, Bytes, FALSE, FALSE, NULL);
    if (!Mdl)
        return FALSE;
    MmBuildMdlForNonPagedPool(Mdl);

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
    Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
    Arg.MapApertureSegment.OffsetInPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE + 16;
    Arg.MapApertureSegment.NumberOfPages = Bytes / PAGE_SIZE;
    Arg.MapApertureSegment.pMdl = Mdl;

    g_WvTablePassthru = WV_TABLE_PASSTHRU;
    DPRINT1("DxgKrnl: wvidpn: ===== PRESENTACION DIRECTA: mapeo de la sombra por el driver (passthru de la tabla: %s) =====\n",
            g_WvTablePassthru ? "SI" : "no");
    Status = WvBuildAndSubmit(Context, &Arg, "presentacion directa: mapeo de la sombra");
    g_WvTablePassthru = FALSE;
    Can = WvCanary(Context);
    DPRINT1("DxgKrnl: wvidpn: PRESENTACION DIRECTA: mapeo -> 0x%lx, canario tras el mapeo %08lx (00cc77cc = canal vivo)\n",
            (ULONG)Status, Can);
    if (Can != 0x00CC77CC)
    {
        DPRINT1("DxgKrnl: wvidpn: *** el mapeo de la sombra deja el canal muerto (passthru %s): la tabla se reaplica y se intenta revivir ***\n",
                WV_TABLE_PASSTHRU ? "SI" : "no");
        WvReapplyDriverTable("tras el passthru");
        if (!WvReviveChannel(Context, "tras el passthru de la tabla"))
            return FALSE;
    }
    if (!NT_SUCCESS(Status))
        return FALSE;

    g_WvDirectSrcVa = (Arg.MapApertureSegment.OffsetInPages) * PAGE_SIZE;
    DxgkIntProbeVramDump("tabla del driver tras el mapeo", g_WvSavedPteAddr, 4);
    WvReapplyDriverTableQuiet();
    DPRINT1("DxgKrnl: wvidpn: PRESENTACION DIRECTA: sombra en la apertura, VA 0x%lx\n", g_WvDirectSrcVa);
    return TRUE;
}

/*
 * 10.40: el comando de la presentacion directa NO llevaba SetRemapComponents (ni ConstA): el
 * motor usaba el remap por defecto (1 byte por elemento) y no copiaba la sombra. El 00cc77cc que
 * se veia en VRAM[ini] lo escribe el CANARIO (Fill con ese patron en 0x300000), no la copia.
 * Ahora el comando lleva SET_REMAP_COMPONENTS explicito (DST_X = SRC_X) y se prueban variantes.
 */
typedef struct _WV_DIRECT_VARIANT
{
    PCSTR Name;
    ULONG Components;   /* SET_REMAP_COMPONENTS (0x708) */
    ULONG Launch;       /* LAUNCH_DMA */
    BOOLEAN PitchIn;    /* emite PITCH_IN/PITCH_OUT (origen PITCH, bit 7 del launch) */
    BOOLEAN Half;       /* elementos de 8 B: la mitad de anchura */
} WV_DIRECT_VARIANT;

static const WV_DIRECT_VARIANT g_WvDirectVariants[] =
{
    { "DST_X=SRC_X 4B x1, launch 0606 (el Fill del driver sin patron)", 0x00030000, 0x0606, FALSE, FALSE },
    { "NVIDIA 0x03136610 (8B->16B, mitad de anchura), launch 0606",     0x03136610, 0x0606, FALSE, TRUE  },
    { "DST_X=SRC_X 4B x1, origen PITCH, launch 0686",                    0x00030000, 0x0686, TRUE,  FALSE },
    { "NVIDIA 0x03136610, origen PITCH, launch 0686",                    0x03136610, 0x0686, TRUE,  TRUE  },
};
#define WV_DIRECT_VARIANT_COUNT (sizeof(g_WvDirectVariants) / sizeof(g_WvDirectVariants[0]))
#define WV_DIRECT_PASSES_PER_VARIANT 3

static ULONG g_WvDirectVariant;
static ULONG g_WvDirectVarPass;

static
NTSTATUS
WvGpuDirectCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ const WV_DIRECT_VARIANT *V)
{
    PULONG W;
    ULONG N = 0;
    ULONG Pitch = Width * 4;
    ULONG Elems = V->Half ? Width / 2 : Width;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    W[N++] = 0x20018014; W[N++] = 0x00000000;
    W[N++] = 0x2001800b; W[N++] = 0x48000001;
    W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;
    W[N++] = 0x200181c2; W[N++] = V->Components;                  /* SET_REMAP_COMPONENTS (DST_X = SRC_X) */
    if (V->PitchIn)
    {
        W[N++] = 0x20028104; W[N++] = Pitch; W[N++] = Pitch;      /* PITCH_IN / PITCH_OUT */
    }
    W[N++] = 0x200181c3; W[N++] = Pitch;
    W[N++] = 0x200381c6; W[N++] = 1; W[N++] = 0; W[N++] = 0;
    W[N++] = 0x200181ca; W[N++] = Pitch;
    W[N++] = 0x200381cd; W[N++] = 1; W[N++] = 0; W[N++] = 0;
    W[N++] = 0x200281c4; W[N++] = Elems; W[N++] = Height;
    W[N++] = 0x200281cb; W[N++] = Elems; W[N++] = Height;
    W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;
    W[N++] = 0x20028106; W[N++] = Elems; W[N++] = Height;
    W[N++] = 0x200180c0; W[N++] = V->Launch;

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    if (g_WvDirectVarPass == 0)
    {
        DPRINT1("DxgKrnl: wvidpn: ===== PRESENTACION DIRECTA: variante %lu [%s]: VA 0x%lx -> 0x%lx, %lux%lu, %lu palabras =====\n",
                g_WvDirectVariant, V->Name, SrcVa, DstVa, Elems, Height, N);
        WvDumpCmd("presentacion directa", W, N);
    }
    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, "presentacion directa");
}

/*
 * Una pasada: la GPU copia la sombra a ScanBase. Devuelve TRUE si el canal sigue vivo.
 * Orden: canario ANTES de la copia (si fuera despues machacaria 128 lineas de la esquina cada pasada),
 * centinelas al empezar cada variante, copia, lectura.
 */
static
BOOLEAN
WvGpuDirectPass(
    _In_ PVOID Context,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG ScanBase,
    _In_ ULONG Pass)
{
    ULONG Mid = (Height / 2) * Width + Width / 2;
    ULONG Last = Width * Height - 1;
    ULONG V0, V1, V2;
    BOOLEAN Written, Same;
    const WV_DIRECT_VARIANT *V;

    if (g_WvDirectVariant >= WV_DIRECT_VARIANT_COUNT)
        return FALSE;
    V = &g_WvDirectVariants[g_WvDirectVariant];

    if (Pass == 0)
        WvReapplyDriverTableQuiet();

    /* Canario: en la busqueda, cada pasada; despues, cada 64 copias (y el canal se revive si hace falta). */
    if (!g_WvDirectOk || (g_WvDirectCopies % 64) == 0)
    {
        if (!WvReviveChannel(Context, "presentacion directa"))
            return FALSE;
    }

    if (!g_WvDirectOk && g_WvDirectVarPass == 0)
    {
        WvVramSet(ScanBase, 0x11111111, 1);
        WvVramSet(ScanBase + Mid * 4, 0x11111111, 1);
        WvVramSet(ScanBase + Last * 4, 0x11111111, 1);
    }

    WvGpuDirectCopy(Context, g_WvDirectSrcVa, 0x50000000 + ScanBase, Width, Height, V);

    V0 = DxgkIntProbeVramRead1(ScanBase);
    V1 = DxgkIntProbeVramRead1(ScanBase + Mid * 4);
    V2 = DxgkIntProbeVramRead1(ScanBase + Last * 4);
    Written = V0 != 0x11111111 && V1 != 0x11111111 && V2 != 0x11111111;
    Same = ((V1 ^ g_WvShadow[Mid]) & 0xFFFFFF) == 0 || ((V2 ^ g_WvShadow[Last]) & 0xFFFFFF) == 0;

    if (!g_WvDirectOk || (g_WvDirectCopies % 256) == 0)
        DPRINT1("DxgKrnl: wvidpn: PRESENTACION DIRECTA pasada %lu (variante %lu, copias %lu): VRAM[ini] %08lx (sombra %08lx), VRAM[mitad] %08lx (sombra %08lx), VRAM[fin] %08lx (sombra %08lx) -> %s\n",
                Pass, g_WvDirectVariant, g_WvDirectCopies, V0, g_WvShadow[0], V1, g_WvShadow[Mid], V2, g_WvShadow[Last],
                Written ? (Same ? "COPIA IGUAL A LA SOMBRA" : "escribe, pero distinto de la sombra") : "nada (11111111)");

    if (!g_WvDirectOk)
    {
        if (Written && Same)
        {
            g_WvDirectOk = TRUE;
            DPRINT1("DxgKrnl: wvidpn: *** HITO: LA GPU COPIA LA SOMBRA A LA VRAM con la variante %lu [%s] ***\n",
                    g_WvDirectVariant, V->Name);
        }
        else if (++g_WvDirectVarPass >= WV_DIRECT_PASSES_PER_VARIANT)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION DIRECTA: la variante %lu no copia: se pasa a la siguiente\n", g_WvDirectVariant);
            g_WvDirectVariant++;
            g_WvDirectVarPass = 0;
            if (g_WvDirectVariant >= WV_DIRECT_VARIANT_COUNT)
                return FALSE;
        }
    }
    return TRUE;
}

/*
 * 10.33: experimento del buffer de paginacion en el segmento 0. MATA el canal:
 * va el ULTIMO.
 */
static
VOID
WvSegment0Experiment(
    _In_ PVOID Context,
    _In_ PVOID hPrimary)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    PHYSICAL_ADDRESS Physical;

#if !WV_EXPERIMENTS
    /* 10.39: NUNCA se envia con SubmitSegment = 0 (la GPU no ve la memoria del sistema). */
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(hPrimary);
    DPRINT1("DxgKrnl: wvidpn: 10.39: WvSegment0Experiment desactivado (el buffer siempre va en el segmento %lu)\n",
            (ULONG)WV_APERTURE_SEGMENT);
    return;
#endif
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
    Arg.Fill.FillSize = WV_PROBE_VRAM_SIZE;
    Arg.Fill.FillPattern = 0x00ABCDEF;
    Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
    Arg.Fill.Destination.SegmentAddress = 0x300000;

    DxgkIntProbeVramDump("destino antes", 0x300000, 4);
    (VOID)WvBuildAndSubmit(Context, &Arg, "relleno con el buffer en el sistema");
    DxgkIntProbeVramDump("destino despues", 0x300000, 4);
    DxgkIntProbeVramDump("destino despues", 0x30FFF0, 4);

    /* Y la cerca, a ver si el driver la ha movido. */
    {
        WV_DDI QueryFence = (WV_DDI)g_MiniportInitData.DxgkDdiQueryCurrentFence;
        ULONG Fence[16];

        RtlZeroMemory(Fence, sizeof(Fence));

        if (QueryFence)
            (VOID)QueryFence(Context, Fence);

        DPRINT1("DxgKrnl: wvidpn: ===== GPU: la cerca tras el envio con el buffer en el sistema: 0x%08lx (enviada %lu) =====\n",
                Fence[0x2C / 4], g_WvPaging.NextFence);
    }

    /* Se vuelve a la apertura para el resto del experimento. */
    g_WvPaging.SubmitSegment = WV_APERTURE_SEGMENT;
    g_WvPaging.SubmitAddress = 0;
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

            DPRINT1("DxgKrnl: wvidpn: ===== GPU: mapeo del buffer de paginacion en la apertura =====\n");
            Status = WvBuildAndSubmit(Context, &Arg, "mapeo de la apertura");


            if (NT_SUCCESS(Status))
            {
                RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
                RtlZeroMemory(&Arg, sizeof(Arg));
                Arg.Operation = WV_OP_FILL;
                Arg.Fill.hAllocation = hPrimary;
                Arg.Fill.FillSize = WV_PROBE_VRAM_SIZE;
                Arg.Fill.FillPattern = 0x00ABCDEF;
                Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
                Arg.Fill.Destination.SegmentAddress = 0x300000;

                DPRINT1("DxgKrnl: wvidpn: ===== GPU: relleno de 4 MB con 0x00ABCDEF en la VRAM fisica 0x300000 =====\n");
                WvSentinelSet(0x11111111);
                WvSentinelReport(0x11111111, "antes del Fill de 4 MB (la CPU acaba de escribir 11111111)");
                DxgkIntProbeVramDump("destino antes", 0x300000, 4);
                Status = WvBuildAndSubmit(Context, &Arg, "relleno por la GPU");
                DxgkIntProbeVramDump("destino despues", 0x300000, 4);
                DxgkIntProbeVramDump("destino despues", 0x30FFF0, 4);
                DxgkIntProbeVramDump("destino despues (+1 MB)", 0x400000, 4);
                DxgkIntProbeVramDump("destino despues (final de 3 MB)", 0x5FFFF0, 4);

                /* Como ha quedado la tabla de la apertura en la VRAM. */
                DxgkIntProbeVramDump("PTE 24..27 de la PDE[10]", 0x7FC270C0, 8);

                /*
                 * Variante 1 (tabla del driver interceptada y escrita por
                 * PRAMIN): quien ha escrito los centinelas? (los 00abcdef del
                 * log 05:22 podian venir de un arranque anterior). Y el rango
                 * medido AHORA, antes de que el Fill de 64 KB y los comandos a
                 * mano toquen la tabla.
                 */
                {
                    ULONG Changed = WvSentinelReport(0x11111111, "tras el Fill de 4 MB (variante 1)");

                    DPRINT1("DxgKrnl: wvidpn: VARIANTE 1 (tabla interceptada): %lu de %lu centinelas escritos por la GPU\n",
                            Changed, (ULONG)RTL_NUMBER_OF(g_WvSentinelAddr));
#if WV_RANGE_MEASURE
                    if (WvCanary(Context) == 0x00CC77CC)
                        WvMeasureVramRange(Context, 13, "justo tras el Fill de 4 MB");
#endif
                }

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

                                g_WvPrimaryForExp = hPrimary;
                                /*
                                 * 10.32: los experimentos matan el canal (log 20-nov 08:21: canario muerto
                                 * antes de la presentacion). La presentacion por GPU va PRIMERO; los
                                 * experimentos se ejecutan despues (g_WvExpDeferred).
                                 */
#if WV_EXPERIMENTS
                                g_WvExpDeferred = TRUE;
#endif
                                g_WvExpSrc = (PULONG)Src;
                                /* El Fill del driver escribio en 0x300000 (canal vivo): la GPU llega a la VRAM. */
                                if (Any)
                                    g_WvGpuReachable = TRUE;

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

            /* 10.33: el experimento del buffer en el segmento 0 MATA el canal (log 20-nov 08:56:
             * la cerca se queda en 5 desde el envio 6). Pasa a WvSegment0Experiment, que se
             * ejecuta al FINAL, despues de la presentacion por GPU. */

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
         * E/G). Si SetVidPnSourceAddress falla, se queda en 0x0 y el blit por
         * CPU sigue como antes.
         */
        if (g_WvMoveScanout && g_WvGpuReachable && hPrimary && WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceAddress))
        {
            WV_ARG_SETVIDPNSOURCEADDRESS Move;
            NTSTATUS MoveStatus;
            ULONG Seen;

            /* Canario: esta mapeada la base del scanout (VA == fisica + 0x50000000)? */
            /* Tabla del driver reaplicada y Fill de 128x128 como el canario (10.34: con Height=1 el
             * log 20-nov 09:12 dio un falso negativo: el Fill de 1 linea no tocaba el primer dword). */
            WvReapplyDriverTableQuiet();
            WvVramSet(g_WvScanoutBase, 0x22222222, 16);
            WvGpuReplayFill(Context, 0x50000000 + g_WvScanoutBase, 0x50000000 + g_WvScanoutBase,
                            0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "base del scanout");
            Seen = DxgkIntProbeVramRead1(g_WvScanoutBase);
            if (Seen != 0x00CC77CC && DxgkIntProbeVramRead1(g_WvScanoutBase + 0x1040) == 0x00CC77CC)
                Seen = 0x00CC77CC;
            if (Seen != 0x00CC77CC && WvReviveChannel(Context, "antes de mover el scanout"))
            {
                WvReapplyDriverTableQuiet();
                WvVramSet(g_WvScanoutBase, 0x22222222, 16);
                WvGpuReplayFill(Context, 0x50000000 + g_WvScanoutBase, 0x50000000 + g_WvScanoutBase,
                                0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "base del scanout (tras revivir)");
                Seen = DxgkIntProbeVramRead1(g_WvScanoutBase);
                if (Seen != 0x00CC77CC && DxgkIntProbeVramRead1(g_WvScanoutBase + 0x1040) == 0x00CC77CC)
                    Seen = 0x00CC77CC;
            }
            g_WvScanoutMapped = (Seen == 0x00CC77CC);
            DPRINT1("DxgKrnl: wvidpn: BASE DEL SCANOUT 0x%lx via Fill VA 0x%lx: %08lx (00cc77cc = MAPEADA, 22222222 = no) -> %s\n",
                    g_WvScanoutBase, 0x50000000 + g_WvScanoutBase, Seen,
                    g_WvScanoutMapped ? "se mueve" : "NO se mueve, scanout en 0x0");
            if (!g_WvScanoutMapped)
                goto SkipMove;

            RtlZeroMemory(&Move, sizeof(Move));
            Move.VidPnSourceId = 0;
            Move.PrimarySegment = WV_PRIMARY_SEGMENT;
            Move.PrimaryAddress = g_WvScanoutBase;
            Move.hAllocation = hPrimary;
            Move.Flags = WV_SETVIDPNSOURCEADDRESS_MODECHANGE;
            MoveStatus = ((WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress)(Context, &Move);
            DPRINT1("DxgKrnl: wvidpn: SCANOUT movido a la fisica 0x%lx (segmento %lu): SetVidPnSourceAddress -> 0x%lx\n",
                    g_WvScanoutBase, (ULONG)WV_PRIMARY_SEGMENT, (ULONG)MoveStatus);
            if (NT_SUCCESS(MoveStatus))
            {
                ScanBase = g_WvScanoutBase;
                /* La cache del frente ya no vale: se vuelca todo a la nueva base. */
                RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);
            }
SkipMove:;
        }

#if WV_GPU_DIRECT
        if (ScanBase == g_WvScanoutBase && g_WvScanoutMapped)
            g_WvDirectActive = WvGpuDirectSetup(Context, Width, Height);
        DPRINT1("DxgKrnl: wvidpn: PRESENTACION DIRECTA POR GPU %s (scanout 0x%llx)\n",
                g_WvDirectActive ? "ACTIVA" : "no disponible: blit por CPU", ScanBase);
#endif
        /*
         * 10.38: B2 (Present del driver) apagado por defecto. El Present con Flags.Blt es el caso especial de
         * NVIDIA (HClone / m_pBlitInterface), exige una estructura completa que no tenemos; en el log del
         * 20-nov 10:23 lanzaba 0xc0000005 y despues el sistema caia (null+0x28 a DISPATCH_LEVEL). La via C
         * (la CPU escribe la sombra por PRAMIN con el swizzle relativo a la base 0x300000) presenta bien.
         */
#if WV_B2_PRESENT
        if (ScanBase == g_WvScanoutBase && g_WvScanoutMapped)
            WvB2DriverBlitToVram(Context, hPrimary, Width, Height);
#else
        if (ScanBase == g_WvScanoutBase && g_WvScanoutMapped)
            DPRINT1("DxgKrnl: wvidpn: 10.38: B2 (Present Blt del driver) apagado; via C: la CPU escribe la sombra por PRAMIN con el swizzle de la base 0x%lx (esperado pixel 0 en +0x%lx, ultimo en +0x%lx)\n",
                    g_WvScanoutBase,
                    DxgkIntProbeExpectedOffset(g_WvScanoutBase, 0, 0, Width),
                    DxgkIntProbeExpectedOffset(g_WvScanoutBase, Width - 1, Height - 1, Width));
#endif
        if (g_WvExpDeferred)
        {
            g_WvExpDeferred = FALSE;
            DPRINT1("DxgKrnl: wvidpn: ===== 10.32: tras la presentacion por GPU (B2/B3) se ejecutan los experimentos diferidos (pueden matar el canal) =====\n");
            WvBlitExperiments(Context, g_WvExpSrc);
            WvSegment0Experiment(Context, hPrimary);
            DxgkIntNvLogDelta("tras los experimentos diferidos");
            /* Lo que dejen los experimentos (tabla, VRAM) se descarta: se repinta todo. */
            RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);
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
#if WV_GPU_DIRECT
            if (g_WvDirectActive)
            {
                /*
                 * 10.40 cadencia: la GPU copia solo si la sombra ha cambiado respecto a la ultima copia
                 * (g_WvFront hace de cache), o durante la busqueda de variante, o en el refresco completo
                 * (g_WvFront relleno de 0xA5 cada 512 pasadas). No es un bucle de copias: ~1 por cambio.
                 */
                BOOLEAN Dirty = !g_WvDirectOk;
                BOOLEAN GpuAlive = TRUE;

                if (!Dirty)
                {
                    SIZE_T Words = (SIZE_T)Width * Height, i;

                    for (i = 0; i < Words; i++)
                    {
                        if (g_WvShadow[i] != g_WvFront[i])
                        {
                            Dirty = TRUE;
                            break;
                        }
                    }
                }
                if (Dirty)
                {
                    if (g_WvDirectOk)
                        RtlCopyMemory(g_WvFront, g_WvShadow, (SIZE_T)Width * Height * 4);
                    GpuAlive = WvGpuDirectPass(Context, Width, Height, (ULONG)ScanBase, Tick);
                    g_WvDirectCopies++;
                }
                if (!GpuAlive)
                {

                    DPRINT1("DxgKrnl: wvidpn: *** PRESENTACION DIRECTA: la GPU mata el canal en la pasada %lu: vuelve el blit por CPU ***\n", Tick);
                    g_WvDirectActive = FALSE;
                    RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);
                }
                else if (!g_WvDirectOk && Tick >= WV_GPU_DIRECT_PASSES)
                {
                    DPRINT1("DxgKrnl: wvidpn: PRESENTACION DIRECTA: tras %lu pasadas la GPU no escribe nada: vuelve el blit por CPU\n", Tick);
                    g_WvDirectActive = FALSE;
                    RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);
                }
                Written = 0;
            }
#endif
            /* 10.39: refresco completo periodico (la GPU/experimentos pueden haber ensuciado la VRAM). */
            if (Tick == 8 || (Tick % 512) == 511)
                RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);
#if WV_GPU_DIRECT
            /* 10.39: si la GPU mata el canal en esta pasada, el blit por CPU copia la sombra ENTERA ya (antes 0 bloques). */
            if (!g_WvDirectActive)
#endif
            Written = DxgkIntProbeVramBlit(ScanBase, g_WvShadow, g_WvFront, Width, Height, Width);

            /*
             * 2) ENCIMA, solo si la GPU ha demostrado que copia
             *    (g_WvGpuFillPrimaryOk) y no se ha desactivado: la
             *    presentacion por GPU. Cualquier fallo de la GPU solo apaga
             *    esta parte, nunca el blit de arriba.
             */
            if (g_WvGpuPresent && g_WvGpuFillPrimaryOk)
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
                /* 10.39: centinela: primer y ultimo pixel de la sombra frente a lo que hay en la VRAM (layout esperado). */
                {
                    ULONG OffFirst = DxgkIntProbeExpectedOffset((ULONG)ScanBase, 0, 0, Width);
                    ULONG OffLast = DxgkIntProbeExpectedOffset((ULONG)ScanBase, Width - 1, Height - 1, Width);
                    ULONG VFirst = DxgkIntProbeVramRead1(ScanBase + OffFirst);
                    ULONG VLast = DxgkIntProbeVramRead1(ScanBase + OffLast);
                    ULONG SFirst = g_WvShadow[0];
                    ULONG SLast = g_WvShadow[(SIZE_T)Width * Height - 1];

                    DPRINT1("DxgKrnl: wvidpn: centinela pasada %lu: bloques %lu; primer pixel VRAM[+0x%lx]=%08lx sombra=%08lx (%s); ultimo VRAM[+0x%lx]=%08lx sombra=%08lx (%s)\n",
                            Tick, Written, OffFirst, VFirst, SFirst,
                            ((VFirst ^ SFirst) & 0xFFFFFF) ? "DISTINTO" : "igual",
                            OffLast, VLast, SLast,
                            ((VLast ^ SLast) & 0xFFFFFF) ? "DISTINTO" : "igual");
                }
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
 * 10.37: DXGK_PRESENTALLOCATIONINFO (Windows 10+: el DDI de Present ya no usa DXGK_ALLOCATIONLIST).
 * El driver (hwContext.cpp:1275) indexa [0]=nulo, [1]=origen, [2]=destino con zancada de 32 bytes;
 * con la lista vieja de 16 bytes y 2 entradas leia [1] en +32 y [2] en +64, fuera del buffer.
 * Campos como ULONG para no depender del alineado de ULONGLONG de GCC (MSVC x86 alinea a 8).
 */
typedef struct _WV_PRESENTINFO
{
    PVOID hDeviceSpecificAllocation;    /* +0x00 */
    ULONG Pad0;
    ULONG VaLow, VaHigh;                /* +0x08 AllocationVirtualAddress */
    ULONG PhysLow, PhysHigh;            /* +0x10 PhysicalAddress */
    ULONG SegmentId;                    /* +0x18 */
    ULONG Pad1;
} WV_PRESENTINFO;
C_ASSERT(sizeof(WV_PRESENTINFO) == 32);

static
VOID
WvFillPresentInfo(
    _Out_writes_(3) WV_PRESENTINFO *Info,
    _In_ PVOID Src, _In_ ULONGLONG SrcPhys, _In_ ULONG SrcSeg,
    _In_ PVOID Dst, _In_ ULONGLONG DstPhys, _In_ ULONG DstSeg)
{
    RtlZeroMemory(Info, 3 * sizeof(*Info));
    Info[1].hDeviceSpecificAllocation = Src;
    Info[1].PhysLow = (ULONG)SrcPhys; Info[1].PhysHigh = (ULONG)(SrcPhys >> 32);
    Info[1].SegmentId = SrcSeg;
    Info[2].hDeviceSpecificAllocation = Dst;
    Info[2].PhysLow = (ULONG)DstPhys; Info[2].PhysHigh = (ULONG)(DstPhys >> 32);
    Info[2].SegmentId = DstSeg;
}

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
    WV_PRESENTINFO List[3];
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

    /* 10.37: [0] nulo, [1] origen (sombra, apertura), [2] destino (primaria, VRAM). */
    WvFillPresentInfo(List, g_WvShadowAlloc, g_WvShadowAddress, WV_APERTURE_SEGMENT,
                      g_WvPrimaryAlloc, 0, 2);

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

    _SEH2_TRY
    {
        Status = Present(g_WvPresentContext, &Arg);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
        DPRINT1("DxgKrnl: wvidpn: present real: excepcion 0x%lx\n", (ULONG)Status);
    }
    _SEH2_END;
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


#if WV_B2_PRESENT
/*
 * 10.32 B2/B3: QUE EL DRIVER BLITEE A LA VRAM.
 * El Present REAL del driver (Blt sombra -> primaria) escribe sus comandos en pDmaBuffer. Se manda por el
 * contexto de PAGINACION (nodo 6; el nodo 0 mata nvlddmkm) y con el destino en la VRAM del scanout:
 *   opcion 2: la lista de allocations da al destino la fisica g_WvScanoutBase (0x300000) en vez de 0;
 *   opcion 1: lista con fisica 0 y se reescribe en los comandos el OffsetOut 0x50000000 -> 0x50000000+base.
 * B3: la VRAM 0x300000.. se rellena con 22222222, la sombra lleva dos centinelas, y tras el envio se
 * escanea la VRAM por PRAMIN: cuantos dwords cambian y donde aparece cada centinela. (La sombra se
 * restaura; el escaneo mira solo los primeros 256 KB de la VRAM.)
 */
/*
 * 10.36: devuelve el scanout a la VRAM tras B2/B3. Sin MODECHANGE y sin contexto (la forma de las
 * llamadas por pasada, que funciona) y bajo SEH: un fallo del driver aqui ya no tumba el sistema.
 */
static
VOID
WvB2ReturnScanout(
    _In_ PVOID Context,
    _In_ PVOID hPrimary)
{
    WV_ARG_SETVIDPNSOURCEADDRESS Back;
    NTSTATUS Status = STATUS_UNSUCCESSFUL;

    if (!WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceAddress) || !hPrimary)
        return;
    RtlZeroMemory(&Back, sizeof(Back));
    Back.VidPnSourceId = 0;
    Back.PrimarySegment = WV_PRIMARY_SEGMENT;
    Back.PrimaryAddress = g_WvScanoutBase;
    Back.hAllocation = hPrimary;
    Back.Flags = 0;
    _SEH2_TRY
    {
        Status = ((WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress)(Context, &Back);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
        DPRINT1("DxgKrnl: wvidpn: B2: *** el driver revento al devolver el scanout (0x%lx) ***\n", (ULONG)Status);
    }
    _SEH2_END;
    DPRINT1("DxgKrnl: wvidpn: B2: scanout devuelto a 0x%lx (hPrimary %p) -> 0x%lx\n", g_WvScanoutBase, hPrimary, (ULONG)Status);
}

static
VOID
WvB2DriverBlitToVram(
    _In_ PVOID Context,
    _In_ PVOID hPrimary,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    WV_DDI Present = (WV_DDI)g_MiniportInitData.DxgkDdiPresent;
    PVOID PresentCtx = g_WvPresentContext ? g_WvPresentContext : g_WvPaging.hContext;
    static const PCSTR Names[2] = { "opcion 2: destino con fisica 0x300000 en la lista", "opcion 1: parche del OffsetOut del comando" };
    ULONG OldFirst, OldLast, Variant;
    ULONG Pixels = Width * Height;
    NTSTATUS Status;

    if (!g_WvShadow || !g_WvPaging.Buffer || !g_WvPaging.Private || !g_WvPaging.hContext || !WvInMiniport(Present))
    {
        DPRINT1("DxgKrnl: wvidpn: B2: faltan datos (sombra %p, buffer %p, contexto %p)\n", g_WvShadow, g_WvPaging.Buffer, g_WvPaging.hContext);
        return;
    }
    {
        BOOLEAN Alive = WvReviveChannel(Context, "antes de B2");

        DPRINT1("DxgKrnl: wvidpn: B2: canal %s antes de empezar (canario %08lx)\n",
                Alive ? "VIVO" : "MUERTO: B2 no se intenta", WvCanary(Context));
        if (!Alive)
            return;
    }

    /* La allocation de la sombra en la apertura (la prepara WvGpuPresent: Create + MapApertureSegment). */
    if (!g_WvShadowAlloc)
    {
        Status = WvGpuPresent(Context, hPrimary, Width, Height);
        DPRINT1("DxgKrnl: wvidpn: B2: allocation de la sombra -> 0x%lx (sombra %p en la apertura 0x%llx)\n",
                (ULONG)Status, g_WvShadowAlloc, g_WvShadowAddress);
        /*
         * 10.36: el scanout se queda en la sombra durante B2/B3 (no hace falta para medir el blit).
         * Devolverlo aqui con MODECHANGE reventaba el driver (EAX 0xCCCCCCCC, CR2 0xCCCCCCD4: el
         * driver recorre el estado de la allocation de origen anterior). Se hace al final, bajo SEH.
         */
        DPRINT1("DxgKrnl: wvidpn: B2: fisica real de la sombra %I64x (el driver la ve en 0x%I64x, pfn 0x%lx); el scanout se devuelve al final\n",
                MmGetPhysicalAddress(g_WvShadow).QuadPart,
                MmGetPhysicalAddress(g_WvShadow).QuadPart + 0x10000000ull,
                (ULONG)((MmGetPhysicalAddress(g_WvShadow).QuadPart + 0x10000000ull) >> 12));
    }
    if (!g_WvShadowAlloc || !g_WvPrimaryAlloc)
    {
        DPRINT1("DxgKrnl: wvidpn: B2: sin allocation de la sombra: se pasa a C\n");
        WvB2ReturnScanout(Context, hPrimary);
        return;
    }

    OldFirst = g_WvShadow[0];
    OldLast = g_WvShadow[Pixels - 1];

    for (Variant = 0; Variant < 2; Variant++)
    {
        WV_DXGKARG_PRESENT Arg;
        WV_PRESENTINFO List[3];
        PUCHAR Dma = g_WvPaging.Buffer + 0x48;
        PULONG Cmd;
        ULONG Used, PrivUsed, Words, k, Patched = 0, Changed, OffFirst, OffLast, Can;

        WvReapplyDriverTableQuiet();
        g_WvShadow[0] = 0x00C0FFEE;
        g_WvShadow[Pixels - 1] = 0x00BEEF01;
        DxgkIntProbeVramFill(g_WvScanoutBase, 0x10000, 0x22222222);

        RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
        RtlZeroMemory(g_WvPaging.Private, WV_PAGING_PRIVATE_SIZE);
        WvFillPresentInfo(List, g_WvShadowAlloc, g_WvShadowAddress, WV_APERTURE_SEGMENT,
                          g_WvPrimaryAlloc, (Variant == 0) ? g_WvScanoutBase : 0, WV_PRIMARY_SEGMENT);

        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.pDmaBuffer = Dma;
        Arg.DmaSize = 0x1000 - 0x48;
        Arg.pDmaBufferPrivateData = g_WvPaging.Private;
        Arg.DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
        Arg.pAllocationList = List;
        Arg.DstRect[2] = Width; Arg.DstRect[3] = Height;
        Arg.SrcRect[2] = Width; Arg.SrcRect[3] = Height;
        Arg.DmaBufferSegmentId = g_WvPaging.SubmitSegment;
        Arg.DmaBufferPhysicalAddress = g_WvPaging.SubmitAddress;
        Arg.Flags = 0;   /* 10.38: sin Blt */

        _SEH2_TRY
        {
            Status = Present(PresentCtx, &Arg);
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
            DPRINT1("DxgKrnl: wvidpn: B2 [%s]: el Present del driver lanzo la excepcion 0x%lx\n", Names[Variant], (ULONG)Status);
        }
        _SEH2_END;
        Used = (ULONG)((PUCHAR)Arg.pDmaBuffer - Dma);
        PrivUsed = (ULONG)((PUCHAR)Arg.pDmaBufferPrivateData - g_WvPaging.Private);
        DPRINT1("DxgKrnl: wvidpn: B2 [%s]: Present del driver -> 0x%lx, %lu bytes de comandos, %lu de privados\n",
                Names[Variant], (ULONG)Status, Used, PrivUsed);
        if (!NT_SUCCESS(Status) || !Used || Used > 0xB00)
            continue;
        Words = Used / 4;
        Cmd = (PULONG)Dma;
        WvDumpCmd("B2: comandos del Present del driver", Cmd, Words);

        /*
         * 10.32: la tabla de PTE de la apertura esta en RAM (PDE[34] -> 0xbd1000, 8 bytes por PTE y 4 KB de VA
         * cada una desde la VA 0x110000000): la PTE de la sombra y las de al lado, en crudo.
         */
        DxgkIntProbeRamPtes(0xbd1000, (ULONG)(g_WvShadowAddress >> 12), 4, "PTE de la sombra");
        DxgkIntProbeRamPtes(0xbd1000, 0, 2, "PTE 0 de la apertura (buffer de paginacion)");

        /* Decodifica cada OffsetIn/OffsetOut de los comandos del Present. */
        for (k = 0; k + 4 < Words; k++)
            if (Cmd[k] == 0x20048100)
                DPRINT1("DxgKrnl: wvidpn: B2 [%s]: comando de copia en +0x%lx: OffsetIn 0x%08lx:%08lx, OffsetOut 0x%08lx:%08lx (la sombra esta en la VA real 0x%llx)\n",
                        Names[Variant], k * 4, Cmd[k + 1], Cmd[k + 2], Cmd[k + 3], Cmd[k + 4],
                        WV_APERTURE_VA_BASE + g_WvShadowAddress);

        /*
         * Un OffsetIn por debajo de 0x40000000 no tiene PDE (PDE[0..7] a cero en el PDB): la GPU
         * falla la pagina y mata el canal. Se lleva a la VA real de la apertura (PDE[34]).
         */
        for (k = 0; k + 4 < Words; k++)
            if (Cmd[k] == 0x20048100 && Cmd[k + 1] == 0 && Cmd[k + 2] < 0x40000000)
            {
                ULONGLONG Fixed = WV_APERTURE_VA_BASE + Cmd[k + 2];

                Cmd[k + 1] = (ULONG)(Fixed >> 32);
                Cmd[k + 2] = (ULONG)Fixed;
                DPRINT1("DxgKrnl: wvidpn: B2 [%s]: OffsetIn parcheado a la VA real de la apertura 0x%llx\n", Names[Variant], Fixed);
            }

        if (Variant == 1)
        {
            for (k = 0; k + 4 < Words; k++)
                if (Cmd[k] == 0x20048100 && Cmd[k + 4] == 0x50000000)
                {
                    Cmd[k + 4] = 0x50000000 + g_WvScanoutBase;
                    Patched++;
                }
            DPRINT1("DxgKrnl: wvidpn: B2: %lu OffsetOut parcheados a 0x%lx\n", Patched, 0x50000000 + g_WvScanoutBase);
        }
        WvSubmitPaging(Context, 0x48, 0x48 + Used, PrivUsed, "B2: Present del driver a la VRAM");

        Changed = DxgkIntProbeVramScan(g_WvScanoutBase, 0x10000, 0x22222222, 0x00C0FFEE, &OffFirst);
        DxgkIntProbeVramScan(g_WvScanoutBase, 0x10000, 0x22222222, 0x00BEEF01, &OffLast);
        DPRINT1("DxgKrnl: wvidpn: B3 [%s]: %lu de 65536 dwords cambian en 0x%lx; centinela primero en +0x%lx, ultimo en +0x%lx (FFFFFFFF = no aparece)\n",
                Names[Variant], Changed, g_WvScanoutBase, OffFirst, OffLast);
        {
            ULONG ExpFirst = DxgkIntProbeExpectedOffset(g_WvScanoutBase, 0, 0, Width);
            ULONG ExpLast = DxgkIntProbeExpectedOffset(g_WvScanoutBase, Width - 1, Height - 1, Width);

            DPRINT1("DxgKrnl: wvidpn: B3 [%s]: layout esperado por el panel (swizzle de la primaria): pixel 0 en +0x%lx, ultimo en +0x%lx; el driver escribio en +0x%lx / +0x%lx -> %s\n",
                    Names[Variant], ExpFirst, ExpLast, OffFirst, OffLast,
                    (OffFirst == ExpFirst && OffLast == ExpLast) ? "MISMO LAYOUT (el scanout lo mostrara bien)" :
                    (OffFirst == 0xFFFFFFFF) ? "sin escritura" :
                    (OffFirst == 0 && OffLast == (Pixels - 1) * 4) ? "LINEAL: el panel espera swizzle, saldra corrupto" : "layout distinto");
        }
        if (OffFirst != 0xFFFFFFFF)
            DPRINT1("DxgKrnl: wvidpn: *** B2 FUNCIONA (%s): el blit del driver escribe la sombra en la VRAM; swizzle: el pixel 0 cae en +0x%lx ***\n",
                    Names[Variant], OffFirst);
        DxgkIntProbeVramDump("B2 VRAM tras el blit del driver", g_WvScanoutBase, 8);

        Can = WvCanary(Context);
        if (Can != 0x00CC77CC && !WvReviveChannel(Context, "tras B2"))
        {
            DPRINT1("DxgKrnl: wvidpn: *** B2 [%s] mata el canal: se para ***\n", Names[Variant]);
            break;
        }
        if (OffFirst != 0xFFFFFFFF)
            break;
    }

    g_WvShadow[0] = OldFirst;
    g_WvShadow[Pixels - 1] = OldLast;
    WvB2ReturnScanout(Context, hPrimary);
    /* La VRAM del scanout quedo manchada (22222222 / blit del driver): se fuerza el repintado por CPU. */
    RtlFillMemory(g_WvFront, (SIZE_T)Pixels * 4, 0xA5);
    DPRINT1("DxgKrnl: wvidpn: B4: si B2 no escribio el centinela, se queda la via C (la CPU copia la sombra a la VRAM por PRAMIN; scanout en 0x%lx)\n",
            g_WvScanoutBase);
}
#endif /* WV_B2_PRESENT */
