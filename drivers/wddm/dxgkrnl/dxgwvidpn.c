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

#include <pseh/pseh2.h>
#include <debug.h>
#include <reactos/rddm/rddm_private.h>

static PULONG g_WvShadow;
/* 10.32: VA REAL de la apertura (PDE[34] del PDB, tabla 0xbd1000 en RAM): 0x1_1000_0000 + desplazamiento del segmento 1. */
#define WV_APERTURE_VA_BASE 0x110000000ull
/* Contexto de presentacion (no de sistema), aparte del de paginacion. */
static PVOID g_WvPresentContext;
static ULONG g_WvPresentNode;
static PULONG g_WvFront;
static ULONG g_WvShadowWidth;
static ULONG g_WvShadowHeight;
static BOOLEAN g_WvShadowTaken;

/* Preparacion de la GPU (apertura, Fill del driver, tabla de PTE): imprescindible para el scanout en 0x300000 */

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
static PVOID g_WvNodeCtx[8];
/* Contexto/nodo al que va el SubmitCommand de la copia del CE (-1 = el de paginacion). */
static LONG g_WvCopyNode = -1;
/*
 * Tamano que se pide al driver en el Fill de la sonda (antes 64 KB). Segun el
 * contrato observado del miniport WDDM 1.3 (Fill virtual) las PTE cubren
 * min(FillSize, TotalSize de la asignacion): la ventana la fija esto.
 */
#define WV_PROBE_VRAM_SIZE 0x400000

/*
 * Tabla de PTE del driver (192 bytes = 24 PTE de 128 KB en la fisica
 * 0x7FC270C0), guardada tal cual cuando se intercepta su copia, para volver a
 * aplicarla (los Fills de 64 KB y los comandos a mano la pisan).
 */
static UCHAR g_WvSavedPte[8192];
static ULONG g_WvSavedPteBytes;
static ULONGLONG g_WvSavedPteAddr;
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
    Arg.hContext = (g_WvCopyNode >= 0 && g_WvNodeCtx[g_WvCopyNode]) ? g_WvNodeCtx[g_WvCopyNode] : g_WvPaging.hContext;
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
    Arg.NodeOrdinal = (g_WvCopyNode == 7) ? g_WvPresentNode : (g_WvCopyNode >= 0) ? (ULONG)g_WvCopyNode : g_WvPaging.Node;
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
    _In_ ULONG SrcHi,
    _In_ ULONG DstHi,
    _In_ ULONG Remap,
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
    W[N++] = 0x20048100; W[N++] = SrcHi; W[N++] = SrcVa; W[N++] = DstHi; W[N++] = DstVa;
    if (UsePattern)
    {
        W[N++] = 0x200381c0; W[N++] = Pattern; W[N++] = 0; W[N++] = 0x00030004;
    }
    else if (Remap)
    {
        /* SetRemapComponents (0x1C2) de NVIDIA para copiar: DST_X = SRC_X (0x03136610). */
        W[N++] = 0x200181c2; W[N++] = Remap;
    }
    W[N++] = 0x200181c3; W[N++] = Pitch;
    W[N++] = 0x200381c6; W[N++] = 1; W[N++] = 0; W[N++] = 0;
    W[N++] = 0x200181ca; W[N++] = Pitch;
    W[N++] = 0x200381cd; W[N++] = 1; W[N++] = 0; W[N++] = 0;
    W[N++] = 0x200281c4; W[N++] = Width; W[N++] = Height;
    W[N++] = 0x200281cb; W[N++] = Width; W[N++] = Height;
    if (Launch & 0x180)
    {
        /* Algun lado en PITCH: PITCH_IN / PITCH_OUT (0x410, 0x414). */
        W[N++] = 0x20028104; W[N++] = Pitch; W[N++] = Pitch;
    }
    W[N++] = 0x20048100; W[N++] = SrcHi; W[N++] = SrcVa; W[N++] = DstHi; W[N++] = DstVa;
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
    return WvGpuReplayFillEx(Context, SrcVa, DstVa, Pattern, UsePattern, Pitch, Width, Height, 0x606, 0, 0, 0, What);
}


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
                                if (Bytes <= sizeof(g_WvSavedPte))
                                {
                                    static ULONG Back[2048];
                                    ULONG d, Bad = 0;
                                    PULONG Src = (PULONG)(g_WvPaging.Buffer + Source);

                                    DxgkIntProbeVramRead(Table, Back, Bytes / 4);
                                    for (d = 0; d < Bytes / 4; d++)
                                        if (Back[d] != Src[d])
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
                                    DPRINT1("DxgKrnl: wvidpn:   tabla en memoria del sistema, escrita: %08lx %08lx %08lx %08lx\n",
                                            Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                    MmUnmapIoSpace(Mapped, Bytes);
                                    Start = (Index + 16) * 4;
                                }
                            }
                        }
                    }
                }

                if (GpuFrom != ~0UL)
                    Start = GpuFrom;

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
    {
        static ULONG Back[2048];

        DxgkIntProbeVramRead(g_WvSavedPteAddr, Back, Words);
        for (d = 0; d < Words; d++)
            if (Back[d] != Src[d])
                Bad++;
    }
    DPRINT1("DxgKrnl: wvidpn: tabla del driver [%s]: %lu bytes reescritos en 0x%llx, %lu dwords distintos al releer\n",
            What, g_WvSavedPteBytes, g_WvSavedPteAddr, Bad);
    DxgkIntProbeVramDump("tabla reaplicada", g_WvSavedPteAddr, 4);
    DxgkIntProbeVramDump("tabla reaplicada (ultima PTE)", g_WvSavedPteAddr + g_WvSavedPteBytes - 16, 4);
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

    WvBuildAndSubmit(Context, &Arg, What);

    /* Copia de los 164 bytes [0x48, 0xEC) que ha construido el driver. */
    if (g_WvPaging.Buffer)
    {
        RtlCopyMemory(g_WvDriverFillCopy, g_WvPaging.Buffer + 0x48, sizeof(g_WvDriverFillCopy));
        g_WvDriverFillCopyValid = TRUE;
    }

    return DxgkIntProbeVramRead1(0x300000);
}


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

static ULONG WvDriverFillExperiment(_In_ PVOID Context, _In_ PVOID hPrimary, _In_ PCSTR What);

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
        ULONG Res = WvDriverFillExperiment(Context, g_WvPrimaryForExp, "revivir con el Fill del driver");
        WvReapplyDriverTableQuiet();   /* el Fill del driver deja la tabla pequena: vuelve la completa */
        Can = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: [%s] Fill del driver -> 0x300000 = %08lx, canario %08lx\n", What, Res, Can);
    }
    DPRINT1("DxgKrnl: wvidpn: [%s] canal %s (canario %08lx)\n", What, Can == 0x00CC77CC ? "REVIVIDO" : "SIGUE MUERTO", Can);
    return Can == 0x00CC77CC;
}


/*
 * 10.48 (punto 1): VRAM AMPLIADA. El driver mapea min(FillSize, TotalSize de la asignacion): con la
 * primaria de 3 MB el Fill de 4 MB solo cubre 3 MB. Aqui se crea una asignacion grande (una
 * "primaria" de 4096x4096x4 = 64 MB; si el driver no la acepta, 2048x2048x4 = 16 MB), se hace el
 * Fill de ese tamano sobre ella y se comprueba con el canario que el EXTREMO de la ventana es
 * alcanzable (VA 0x50000000 + fisica). g_WvVramBytes = bytes de VRAM alcanzables desde 0x300000.
 */
static ULONG g_WvVramBytes = WV_PROBE_VRAM_SIZE;

static
VOID
WvEnlargeVram(
    _In_ PVOID Context)
{
    static const ULONG Sides[] = { 4096, 2048 };
    ULONG Try;

    for (Try = 0; Try < RTL_NUMBER_OF(Sides); Try++)
    {
        DXGK_ALLOCATIONINFO Big;
        WV_ARG_BUILDPAGINGBUFFER Arg;
        ULONG Size = Sides[Try] * Sides[Try] * 4;
        ULONG FarPhys = 0x300000 + Size - 0x200000;
        ULONG Seen;
        NTSTATUS Status;

        DxgkIntProbeCreateSurface(Context, Sides[Try], Sides[Try], &Big);
        DPRINT1("DxgKrnl: wvidpn: VRAM ampliada: asignacion de %lu MB (%lux%lu) -> handle %p, tamano que dice el driver %lu\n",
                Size >> 20, Sides[Try], Sides[Try], Big.hAllocation, (ULONG)Big.Size);
        if (!Big.hAllocation)
            continue;

        RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.Operation = WV_OP_FILL;
        Arg.Fill.hAllocation = Big.hAllocation;
        Arg.Fill.FillSize = Size;
        Arg.Fill.FillPattern = 0x00ABCDEF;
        Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
        Arg.Fill.Destination.SegmentAddress = 0x300000;
        Status = WvBuildAndSubmit(Context, &Arg, "relleno de la VRAM ampliada");
        DPRINT1("DxgKrnl: wvidpn: VRAM ampliada: Fill de %lu MB -> 0x%lx, tabla guardada %lu bytes en 0x%llx\n",
                Size >> 20, (ULONG)Status, g_WvSavedPteBytes, g_WvSavedPteAddr);

        /* Canario cerca (el canal sigue vivo?) y en el extremo de la ventana (esta mapeada?). */
        if (!WvReviveChannel(Context, "tras ampliar la VRAM"))
            return;
        WvReapplyDriverTableQuiet();
        WvVramSet(FarPhys, 0x22222222, 16);
        WvGpuReplayFill(Context, 0x50000000 + FarPhys, 0x50000000 + FarPhys, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80,
                        "extremo de la VRAM ampliada");
        Seen = DxgkIntProbeVramRead1(FarPhys);
        if (Seen != 0x00CC77CC && DxgkIntProbeVramRead1(FarPhys + 0x1040) == 0x00CC77CC)
            Seen = 0x00CC77CC;
        DPRINT1("DxgKrnl: wvidpn: VRAM AMPLIADA: extremo 0x%lx (VA 0x%lx): %08lx (00cc77cc = MAPEADO) -> %s\n",
                FarPhys, 0x50000000 + FarPhys, Seen, Seen == 0x00CC77CC ? "SE VEN LOS BYTES" : "NO");
        if (Seen == 0x00CC77CC)
        {
            g_WvVramBytes = Size;
            DPRINT1("DxgKrnl: wvidpn: VRAM ampliada a %lu MB (0x300000..0x%lx)\n", Size >> 20, 0x300000 + Size);
            return;
        }
        WvReviveChannel(Context, "ampliacion fallida");
    }
    DPRINT1("DxgKrnl: wvidpn: la VRAM no se pudo ampliar: se queda en %lu MB\n", g_WvVramBytes >> 20);
}

/*
 * 10.48 (punto 2): QUE LA GPU LEA LA RAM. La GPU solo lee las VA que tienen PDE: la apertura esta en
 * la PDE[34] (VA 0x110000000), cuya tabla pequena esta en la RAM del sistema. Aqui se copia esa
 * tabla (2048 PTE = 8 MB) a la VRAM (0x10000000), se le anaden las PTE de un buffer de prueba de
 * 256 KB (PTE 2048.., VA 0x110800000), se apunta la PDE[34] a la tabla de la VRAM, se invalida la
 * MMU y la GPU copia de esa VA a la VRAM (remap de NVIDIA 0x03136610, DST_X = SRC_X). Se cuenta
 * cuantos dwords del destino valen el patron del buffer (sin depender del layout). Al terminar se
 * restaura la PDE[34]. Canario antes y despues. Solo si la VRAM ampliada deja sitio al destino.
 */
#define WV_RAM_TABLE_VRAM   0x10000000ull
#define WV_RAM_DST_PHYS     0x700000
#define WV_RAM_SRC_PHYS     0x800000        /* origen del control VRAM->VRAM (VA 0x50800000) */
#define WV_RAM_SPAN         0x90000         /* bytes que toca la copia (128 lineas de pitch 0x1040) */
#define WV_RAM_PATTERN      0xA5C3E1F0
#define WV_RAM_FILL         0x22222222

/*
 * 10.51: EL COMANDO DE COPIA REAL DE NVIDIA (miniport WDDM 1.3, pipelineLinearTransfer), en el subcanal 4 del
 * CE (cabecera 0x2xxx8yyy: subcanal = bits 15:13 = 4). Una sola rafaga de 8 palabras desde NV90B5_OFFSET_IN_UPPER
 * (0x400): src_hi, src_lo, dst_hi, dst_lo, PITCH_IN, PITCH_OUT, LINE_LENGTH_IN, LINE_COUNT, y LAUNCH_DMA (0x300) con
 * NON_PIPELINED(2) | FLUSH(4) | SRC_PITCH(0x80) | DST_PITCH(0x100) [| MULTI_LINE(0x200)] y SIN REMAP: 0x186 una
 * linea, 0x386 multilinea. Sin SetRemapComponents ni ningun otro metodo. "Prefijo" = los dos metodos con los que
 * empieza el buffer de Fill que si funciona (0x20018014 y 0x2001800b).
 */
static
NTSTATUS
WvGpuNvCopy(
    _In_ PVOID Context,
    _In_ ULONGLONG SrcVa,
    _In_ ULONGLONG DstVa,
    _In_ ULONG Pitch,
    _In_ ULONG LineLength,
    _In_ ULONG LineCount,
    _In_ ULONG Launch,
    _In_ BOOLEAN Prefix,
    _In_ PCSTR What)
{
    PULONG W;
    ULONG N = 0;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    if (Prefix)
    {
        W[N++] = 0x20018014; W[N++] = 0x00000000;
        W[N++] = 0x2001800b; W[N++] = 0x48000001;
    }
    W[N++] = 0x20088100;
    W[N++] = (ULONG)(SrcVa >> 32); W[N++] = (ULONG)SrcVa;
    W[N++] = (ULONG)(DstVa >> 32); W[N++] = (ULONG)DstVa;
    W[N++] = Pitch; W[N++] = Pitch; W[N++] = LineLength; W[N++] = LineCount;
    W[N++] = 0x200180c0; W[N++] = Launch;

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: copia NVIDIA [%s]: VA 0x%llx -> 0x%llx, pitch 0x%lx, linea 0x%lx x %lu, launch 0x%lx, prefijo %s, %lu palabras =====\n",
            What, SrcVa, DstVa, Pitch, LineLength, LineCount, Launch, Prefix ? "si" : "no", N);
    WvDumpCmd(What, W, N);

    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}

/*
 * Un intento de copia (WV_RAM_SPAN bytes lineales): rellena el destino con WV_RAM_FILL, manda la copia desde SrcVa
 * (64 bits) y cuenta los dwords del destino que valen el patron (Matches), los que cambiaron a otra cosa (Others) y
 * los que siguen intactos. Prueba las variantes del comando de NVIDIA hasta que una toque el destino y la recuerda.
 * Devuelve cuantos dwords TOCO la GPU (Matches + Others): 0 = comando descartado.
 */
static LONG Known = -1;
/*
 * 10.54: el log del 20-nov 17:47 mostro que la PRIMERA copia en el contexto KERNEL (ranura 7, Flags 0) deja el canal muerto
 * para siempre (ni el Fill conocido ni la tabla reaplicada lo reviven), y que todos los nodos system probados DESPUES
 * lo fueron sobre un canal muerto (no cuentan). Ese contexto se salta por defecto (WV_SCAN_KERNEL_CE=1 lo reactiva) y de
 * los nodos 0..6 (un solo canal system) se prueba uno (WV_SCAN_ALL_SYSTEM=1 los prueba todos).
 */
#ifndef WV_TRY_OLD_COPY
#define WV_TRY_OLD_COPY 0
#endif
#ifndef WV_SCAN_KERNEL_CE
#define WV_SCAN_KERNEL_CE 0
#endif
#ifndef WV_SCAN_ALL_SYSTEM
#define WV_SCAN_ALL_SYSTEM 0
#endif

/* 10.53: TRUE = el canal murio tras un intento de copia y no revive: seguir probando no dice nada. */
static BOOLEAN g_WvCopyChannelLost = FALSE;

static
ULONG
WvRamCopyTry(
    _In_ PVOID Context,
    _In_ ULONGLONG SrcVa,
    _In_ PCSTR What)
{
    static const struct { BOOLEAN Prefix; ULONG Launch; ULONG Pitch; ULONG Line; ULONG Count; } Variants[] = {
        { FALSE, 0x186, 0x1000, WV_RAM_SPAN,  1 },      /* exacto: una linea lineal */
        { FALSE, 0x386, 0x1000, 0x1000, WV_RAM_SPAN / 0x1000 },  /* multilinea */
        { TRUE,  0x186, 0x1000, WV_RAM_SPAN,  1 },
        { TRUE,  0x386, 0x1000, 0x1000, WV_RAM_SPAN / 0x1000 },
    };
    static ULONG Fill[0x1000];
    ULONG v, k, Matches = 0, Others = 0, Total = WV_RAM_SPAN / 4;
    CHAR Name[96];

    for (v = 0; v < RTL_NUMBER_OF(Variants); v++)
    {
        if (Known >= 0 && (LONG)v != Known)
            continue;

        for (k = 0; k < 0x1000; k++)
            Fill[k] = WV_RAM_FILL;
        for (k = 0; k < WV_RAM_SPAN / 0x4000 + 1; k++)
            DxgkIntProbeVramWrite(WV_RAM_DST_PHYS + k * 0x4000, Fill, 0x1000);

        _snprintf(Name, sizeof(Name), "%s / v%lu", What, v);
        WvGpuNvCopy(Context, SrcVa, 0x50000000ull + WV_RAM_DST_PHYS, Variants[v].Pitch, Variants[v].Line,
                    Variants[v].Count, Variants[v].Launch, Variants[v].Prefix, Name);

        DxgkIntProbeVramCount(WV_RAM_DST_PHYS, Total, WV_RAM_PATTERN, WV_RAM_FILL, &Matches, &Others);
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM [%s]: origen VA 0x%llx: %lu dwords con el patron, %lu otros, %lu intactos de %lu -> %s\n",
                Name, SrcVa, Matches, Others, Total - Matches - Others, Total,
                Matches ? "*** COPIO EL PATRON ***" : (Others ? "la GPU escribio otra cosa" : "DESCARTADO (no toco nada)"));
        DxgkIntProbeVramDump(Name, WV_RAM_DST_PHYS, 4);
        if (Matches || Others)
        {
            Known = (LONG)v;
            return Matches + Others;
        }
        if (!WvReviveChannel(Context, "tras la variante de copia"))
        {
            g_WvCopyChannelLost = TRUE;
            DPRINT1("DxgKrnl: wvidpn: GPU lee RAM [%s]: EL INTENTO MATO EL CANAL y no revive: se aborta el barrido (los demas intentos serian sobre un canal muerto)\n", Name);
            break;
        }
    }
    return 0;
}

/*
 * 10.52: el driver tiene dos canales por motor, "system" (PBDMA) y "kernel" (CE); con CE paging el canal 0 es el CE.
 * Se prueba la copia VRAM->VRAM en cada uno de los contextos creados (nodos 0..6, el 0 primero). Con canario antes y
 * despues de cada intento. Devuelve el nodo en el que se movio el destino (queda fijado en g_WvCopyNode) o -1.
 */
static
__attribute__((unused))
LONG
WvCopyNodeScan(
    _In_ PVOID Context,
    _In_ ULONGLONG SrcVa)
{
    LONG Idx, Node;
    CHAR Name[96];

    g_WvCopyChannelLost = FALSE;
    /*
     * miniport WDDM 1.3: un contexto con Flags.SystemContext=1 usa getSystemChannel() (TODOS comparten ese canal,
     * sea cual sea el nodo); uno con Flags 0 y sin pPrivateDriverData es "kernel" y usa getKernelChannel() (el CE con CE
     * paging). Los nodos 0..6 son system (mismo canal); el KERNEL es el de presentacion (ranura 7): va primero.
     */
    for (Idx = WV_SCAN_KERNEL_CE ? 0 : 1; Idx < (LONG)RTL_NUMBER_OF(g_WvNodeCtx); Idx++)
    {
        ULONG Moved;

        Node = (Idx == 0) ? 7 : Idx - 1;

        if (!g_WvNodeCtx[Node])
            continue;
        g_WvCopyNode = -1;
        WvReviveChannel(Context, "antes del contexto");
        DPRINT1("DxgKrnl: wvidpn: ===== COPIA EN EL CONTEXTO nodo %ld (handle %p%s) =====\n",
                Node, g_WvNodeCtx[Node], Node == 7 ? ", KERNEL (presentacion, Flags 0)" : (g_WvNodeCtx[Node] == g_WvPaging.hContext ? ", el de paginacion (system)" : ", system"));
        g_WvCopyNode = Node;
        Known = -1;
        _snprintf(Name, sizeof(Name), "nodo %ld", Node);
        Moved = WvRamCopyTry(Context, SrcVa, Name);
        g_WvCopyNode = -1;
        DPRINT1("DxgKrnl: wvidpn: CONTEXTO nodo %ld (handle %p): destino %s, %lu dwords\n",
                Node, g_WvNodeCtx[Node], Moved ? "*** SE MOVIO ***" : "intacto", Moved);
        if (!WvReviveChannel(Context, "tras el contexto"))
            g_WvCopyChannelLost = TRUE;
        if (g_WvCopyChannelLost)
            break;
        if (Moved)
        {
            g_WvCopyNode = Node;    /* los siguientes controles usan este contexto */
            return Node;
        }
        if (Node != 7 && !WV_SCAN_ALL_SYSTEM)
            break;      /* los nodos 0..6 son el MISMO canal system: probar uno basta */
    }
    Known = -1;
    return -1;
}

static
VOID
WvDumpPde(
    _In_ ULONGLONG Pdb,
    _In_ PCSTR When)
{
    ULONG P[2], Idx;

    for (Idx = 33; Idx <= 35; Idx++)
    {
        DxgkIntProbeVramRead(Pdb + Idx * 8, P, 2);
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: PDE[%lu] %s (leida de la VRAM en PDB 0x%llx + 0x%lx): dword0 %08lx dword1 %08lx -> tabla 0x%llx, flags %lx\n",
                Idx, When, Pdb, Idx * 8, P[0], P[1], (ULONGLONG)(P[1] & 0xFFFFFFF0) << 8, P[1] & 0xF);
    }
}

/*
 * 10.54 CONTROL 0 (la via barata): puede la GPU ESCRIBIR en la RAM del sistema a traves de una PTE nuestra?
 * Usa SOLO el Fill del driver (el unico comando que se sabe que la GPU ejecuta). Se busca en la tabla de PTE
 * TableBase la PTE de la fisica WV_RAM_DST_PHYS y se reescribe como PTE de RAM (Pages paginas de PageBytes).
 *
 * CORRECCION (log 18:06): la tabla de 0x7fc27000 (dword0 de la PDE[10]) es de paginas GRANDES de 128 KB (las PTE
 * 00003001, 00003201... avanzan 0x200 = 128 KB), y la busqueda anterior exigia PTE de 4 KB consecutivas (paso 0x10),
 * asi que no podia encontrar nada. Ahora el paso depende de PageBytes. La tabla de paginas pequenas de esa PDE es la
 * de dword1 (0x7faa0000).
 */
#define WV_CTRL0_MAXPTE 32

static
BOOLEAN
WvFillToRamPte(
    _In_ PVOID Context,
    _In_ ULONGLONG Pdb,
    _In_ PULONG Buf,
    _In_ ULONGLONG BufPhys,
    _In_ ULONG RamFlags,
    _In_ ULONG RamDword1,
    _In_ BOOLEAN KeepKind,
    _In_ ULONGLONG TableBase,
    _In_ ULONG PageBytes,
    _In_ ULONG Pages,
    _In_ PCSTR Name)
{
    static ULONG Tab[0x2000], Orig[WV_CTRL0_MAXPTE * 2], New[WV_CTRL0_MAXPTE * 2], Fill[0x400], Back[WV_CTRL0_MAXPTE * 2];
    const ULONG Stride = PageBytes >> 8;
    const ULONG Want0 = (ULONG)((WV_RAM_DST_PHYS >> 8) & 0xFFFFFFF0);
    ULONGLONG PteAddr = 0;
    ULONG Chunk, i, k, Bad, InRam = 0, RamOther = 0, InVram = 0, VramOther = 0, Rows;
    ULONG TotalBytes = Pages * PageBytes, Total = TotalBytes / 4, Present = 0;

    if (Pages > WV_CTRL0_MAXPTE)
        return FALSE;
    if (!WvReviveChannel(Context, "antes del control 0"))
        return FALSE;

    for (Chunk = 0; Chunk < 2 && !PteAddr; Chunk++)
    {
        DxgkIntProbeVramRead(TableBase + Chunk * 0x8000ull, Tab, 0x2000);
        for (i = 0; i + 2 * Pages <= 0x2000; i += 2)
        {
            if (Tab[i] & 1)
                Present++;
            if ((Tab[i] & 1) && (Tab[i] & 0xFFFFFFF0) == Want0 && (Tab[i + 2] & 0xFFFFFFF0) == Want0 + Stride)
            {
                PteAddr = TableBase + Chunk * 0x8000ull + i * 4ull;
                RtlCopyMemory(Orig, &Tab[i], Pages * 8);
                break;
            }
        }
    }
    if (!PteAddr)
    {
        DPRINT1("DxgKrnl: wvidpn: CONTROL 0 [%s]: sin PTE de la fisica 0x%x en 0x%llx (paginas de 0x%lx, %lu PTE presentes vistas), no se hace\n",
                Name, WV_RAM_DST_PHYS, TableBase, PageBytes, Present);
        return FALSE;
    }
    DPRINT1("DxgKrnl: wvidpn: CONTROL 0 [%s]: PTE de la fisica 0x%x en la VRAM 0x%llx = %08lx %08lx; se cambian %lu PTE (paginas de 0x%lx) por las de la RAM 0x%llx\n",
            Name, WV_RAM_DST_PHYS, PteAddr, Orig[0], Orig[1], Pages, PageBytes, BufPhys);

    for (k = 0; k < Pages; k++)
    {
        New[k * 2] = (ULONG)(((BufPhys + (ULONGLONG)k * PageBytes) >> 8) & 0xFFFFFFF0) | (RamFlags & 0xF);
        /* dword1 (Kepler): bit0 VOL, bits2:1 APERTURE (3 = sistema no coherente, 2 = coherente), bits11:4 KIND.
         * RamDword1 trae VOL+APERTURE; si KeepKind, se conserva el KIND de la PTE original (0xFE en la tabla grande). */
        New[k * 2 + 1] = RamDword1 | (KeepKind ? (Orig[1] & 0xFF0) : 0);
    }
    DPRINT1("DxgKrnl: wvidpn: CONTROL 0 [%s]: PTE dword0 = ((0x%llx >> 12) << 4) | flags = %08lx (original %08lx = fisica 0x%llx); dword1 = %08lx (VOL %lu, apertura %lu, kind 0x%lx; original kind 0x%lx)\n",
            Name, BufPhys, New[0], Orig[0], (ULONGLONG)(Orig[0] >> 4) << 12, New[1], New[1] & 1, (New[1] >> 1) & 3, (New[1] >> 4) & 0xFF, (Orig[1] >> 4) & 0xFF);
    for (k = 0; k < 0x400; k++)
        Fill[k] = WV_RAM_FILL;
    for (k = 0; k < Total; k++)
        Buf[k] = WV_RAM_FILL;
    for (k = 0; k < TotalBytes / 0x1000; k++)
        DxgkIntProbeVramWrite(WV_RAM_DST_PHYS + k * 0x1000ull, Fill, 0x400);

    DxgkIntProbeVramWrite(PteAddr, New, Pages * 2);
    DxgkIntProbeVramRead(PteAddr, Back, Pages * 2);
    for (k = 0, Bad = 0; k < Pages * 2; k++)
        if (Back[k] != New[k])
            Bad++;
    DPRINT1("DxgKrnl: wvidpn: CONTROL 0 [%s]: PTE nueva %08lx %08lx escrita, %lu dwords distintos al releer\n", Name, New[0], New[1], Bad);
    DxgkIntProbeMmuInvalidate(Pdb);

    Rows = (TotalBytes - 0x80) / 0x1040 + 1;
    WvGpuReplayFill(Context, 0x50000000 + WV_RAM_DST_PHYS, 0x50000000 + WV_RAM_DST_PHYS, 0x00CC77CC, TRUE, 0x1040, 0x80, Rows,
                    "control 0: Fill hacia la RAM");

    for (k = 0; k < Total; k++)
    {
        if (Buf[k] == 0x00CC77CC)
            InRam++;
        else if (Buf[k] != WV_RAM_FILL)
            RamOther++;
    }
    DxgkIntProbeVramCount(WV_RAM_DST_PHYS, Total, 0x00CC77CC, WV_RAM_FILL, &InVram, &VramOther);
    DPRINT1("DxgKrnl: wvidpn: CONTROL 0 [%s]: en la RAM %lu dwords con el patron y %lu otros; en la VRAM %lu con el patron y %lu otros (de %lu) -> %s\n",
            Name, InRam, RamOther, InVram, VramOther, Total,
            InRam ? "*** LA GPU ESCRIBE EN LA RAM A TRAVES DE NUESTRA PTE ***" :
            (InVram ? "el Fill fue a la VRAM: la MMU NO siguio la PTE nueva (cache o invalidacion)" : "el Fill no toco ni la RAM ni la VRAM (falta de pagina o canal)"));
    DxgkIntProbeVramDump("control 0 VRAM", WV_RAM_DST_PHYS, 4);

    DxgkIntProbeVramWrite(PteAddr, Orig, Pages * 2);
    DxgkIntProbeMmuInvalidate(Pdb);
    WvReviveChannel(Context, "tras el control 0");
    return InRam != 0;
}

/*
 * 10.54b LA PLANTILLA DE COPIA DEL PROPIO DRIVER (la que se ve en el log en "cmd +c0", la copia de tabla de PTE a una
 * direccion fisica que hacemos por CPU): se manda TAL CUAL, con el mismo orden y metodos, cambiando solo origen,
 * destino y modos:
 *   20028098 SRC_PHYS_MODE DST_PHYS_MODE            (metodos 0x260/0x264; 0 = VRAM, 1/2 = memoria del sistema)
 *   20068102 DST_HI DST_LO PITCH_IN PITCH_OUT LINE_LENGTH LINE_COUNT   (0x408..)
 *   20018101 SRC_LO ; 20018100 SRC_HI                (NOTESE el orden: lo antes que hi, como el driver)
 *   200180c0 LAUNCH                                  (0x2186 = 0x186 + DST_TYPE fisico; 0x3186 = origen tambien fisico)
 * Mucho mas corta que la de WvGpuNvCopy y con SET_PHYS_MODE, que esa no lleva.
 */
static
NTSTATUS
WvGpuTplCopy(
    _In_ PVOID Context,
    _In_ ULONGLONG SrcAddr,
    _In_ ULONG SrcMode,
    _In_ ULONGLONG DstAddr,
    _In_ ULONG DstMode,
    _In_ ULONG Pitch,
    _In_ ULONG Bytes,
    _In_ ULONG Launch,
    _In_ BOOLEAN Prefix,
    _In_ PCSTR What)
{
    PULONG W;
    ULONG N = 0;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);
    if (Prefix)
    {
        W[N++] = 0x20018014; W[N++] = 0x00000000;
        W[N++] = 0x2001800b; W[N++] = 0x48000001;
    }
    W[N++] = 0x20028098; W[N++] = SrcMode; W[N++] = DstMode;
    W[N++] = 0x20068102; W[N++] = (ULONG)(DstAddr >> 32); W[N++] = (ULONG)DstAddr;
    W[N++] = Pitch; W[N++] = Pitch; W[N++] = Bytes; W[N++] = 1;
    W[N++] = 0x20018101; W[N++] = (ULONG)SrcAddr;
    W[N++] = 0x20018100; W[N++] = (ULONG)(SrcAddr >> 32);
    W[N++] = 0x200180c0; W[N++] = Launch;

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: plantilla del driver [%s]: 0x%llx (modo %lu) -> 0x%llx (modo %lu), pitch 0x%lx, %lu bytes, launch 0x%lx, prefijo %s, %lu palabras =====\n",
            What, SrcAddr, SrcMode, DstAddr, DstMode, Pitch, Bytes, Launch, Prefix ? "si" : "no", N);
    WvDumpCmd(What, W, N);
    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}

#define WV_TPL_BYTES 0x4000

/*
 * Un intento con la plantilla (variantes: prefijo si/no x pitch del driver 0xfffff000 / pitch = bytes). El destino es la
 * VRAM WV_RAM_DST_PHYS (se mira por PRAMIN) o, si DstRam, el buffer de RAM Buf (se mira por CPU). Devuelve los dwords
 * del destino que valen el patron de origen (WV_RAM_PATTERN). Si un intento mata el canal, g_WvCopyChannelLost.
 */
static
ULONG
WvTplTry(
    _In_ PVOID Context,
    _In_ ULONGLONG SrcAddr,
    _In_ ULONG SrcMode,
    _In_ ULONGLONG DstAddr,
    _In_ ULONG DstMode,
    _In_ BOOLEAN DstRam,
    _In_ PULONG Buf,
    _In_ ULONG Launch,
    _In_ PCSTR Name)
{
    static ULONG Fill[0x400];
    static const struct { BOOLEAN Prefix; ULONG Pitch; } Variants[] = {
        { FALSE, 0xfffff000 }, { TRUE, 0xfffff000 }, { FALSE, WV_TPL_BYTES }, { TRUE, WV_TPL_BYTES },
    };
    ULONG v, k, Matches, Others, Total = WV_TPL_BYTES / 4;
    CHAR N[112];

    if (g_WvCopyChannelLost)
        return 0;
    for (v = 0; v < RTL_NUMBER_OF(Variants); v++)
    {
        for (k = 0; k < 0x400; k++)
            Fill[k] = WV_RAM_FILL;
        if (DstRam)
        {
            for (k = 0; k < Total; k++)
                Buf[k] = WV_RAM_FILL;
        }
        else
        {
            for (k = 0; k < WV_TPL_BYTES / 0x1000; k++)
                DxgkIntProbeVramWrite(WV_RAM_DST_PHYS + k * 0x1000ull, Fill, 0x400);
        }
        _snprintf(N, sizeof(N), "%s / t%lu", Name, v);
        WvGpuTplCopy(Context, SrcAddr, SrcMode, DstAddr, DstMode, Variants[v].Pitch, WV_TPL_BYTES, Launch, Variants[v].Prefix, N);

        Matches = Others = 0;
        if (DstRam)
        {
            for (k = 0; k < Total; k++)
            {
                if (Buf[k] == WV_RAM_PATTERN)
                    Matches++;
                else if (Buf[k] != WV_RAM_FILL)
                    Others++;
            }
        }
        else
            DxgkIntProbeVramCount(WV_RAM_DST_PHYS, Total, WV_RAM_PATTERN, WV_RAM_FILL, &Matches, &Others);
        DPRINT1("DxgKrnl: wvidpn: PLANTILLA [%s]: %lu dwords con el patron, %lu otros, %lu intactos de %lu -> %s\n",
                N, Matches, Others, Total - Matches - Others, Total,
                Matches ? "*** COPIO EL PATRON ***" : (Others ? "la GPU escribio otra cosa" : "DESCARTADO"));
        if (Matches || Others)
            return Matches + Others;
        if (!WvReviveChannel(Context, "tras la plantilla"))
        {
            g_WvCopyChannelLost = TRUE;
            DPRINT1("DxgKrnl: wvidpn: PLANTILLA [%s]: EL INTENTO MATO EL CANAL y no revive: se abortan las pruebas de copia\n", N);
            return 0;
        }
    }
    return 0;
}

static
VOID
WvGpuReadRamExperiment(
    _In_ PVOID Context)
{
    ULONGLONG Pdb, TablePhys;
    ULONG Old[2], Pte0[2], Pde1, k, Var, FillVar, Mode, Copied, Touched = 0, Bad;
    PULONG Table = NULL, Readback = NULL, Buf = NULL, RamTable = NULL;
    PHYSICAL_ADDRESS Low, High, Skip, BufPhys, RamTablePhys;
    static ULONG Fill[0x1000];
    static const struct { PCSTR Name; BOOLEAN InRam; ULONG Flags; } Variants[] = {
        { "tabla copiada a la VRAM, flags 1", FALSE, 0x1 },
        { "tabla copiada a la VRAM, flags 5 (volatil)", FALSE, 0x5 },
        { "tabla nueva en la RAM, flags 7 como el driver", TRUE, 0x7 },
    };

    if (g_WvVramBytes < 0x1000000)
    {
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: sin VRAM ampliada (%lu MB), no se prueba\n", g_WvVramBytes >> 20);
        return;
    }
    if (!WvReviveChannel(Context, "antes de leer la RAM"))
        return;

    if (!DxgkIntProbeFindPdb(&Pdb))
    {
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: no se encuentra el PDB\n");
        return;
    }
    /* (a) La PDE esta en la VRAM (en el PDB), no en la RAM: se lee por PRAMIN. Lo que esta en la RAM es su TABLA. */
    WvDumpPde(Pdb, "ANTES");
    DxgkIntProbeVramRead(Pdb + 34 * 8, Old, 2);
    DxgkIntProbeVramRead(Pdb + 10 * 8, Pte0, 2);
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: PDE[10] (ventana de la VRAM, 0x50000000) = %08lx %08lx (dword0 = tabla de paginas GRANDES 128 KB, dword1 = tabla de pequenas)\n", Pte0[0], Pte0[1]);
    if ((Old[1] & 3) < 2 || !(Old[1] & 0xFFFFFFF0))
    {
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: la PDE[34] no tiene tabla pequena en la RAM, no se prueba\n");
        return;
    }
    /* (b) La tabla esta donde dice el dword1 de la PDE (<<8). */
    TablePhys = (ULONGLONG)(Old[1] & 0xFFFFFFF0) << 8;

    Low.QuadPart = 0;
    High.QuadPart = 0xFFFFFFFFull;
    Skip.QuadPart = 0;
    Buf = MmAllocateContiguousMemorySpecifyCache(0x40000, Low, High, Skip, MmNonCached);
    RamTable = MmAllocateContiguousMemorySpecifyCache(0x8000, Low, High, Skip, MmNonCached);
    Table = ExAllocatePoolWithTag(NonPagedPool, 0x8000, WV_TAG);
    Readback = ExAllocatePoolWithTag(NonPagedPool, 0x8000, WV_TAG);
    if (!Buf || !Table || !Readback || !RamTable)
        goto Done;

    RtlZeroMemory(Table, 0x8000);
    if (!DxgkIntProbeReadRam(TablePhys, Table, 0x4000))
    {
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: no se puede leer la tabla de la RAM 0x%llx\n", TablePhys);
        goto Done;
    }
    Pte0[0] = Table[0];
    Pte0[1] = Table[1];
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: tabla de la RAM 0x%llx, PTE 0 = %08lx %08lx, PTE 1 = %08lx %08lx, PTE 2047 = %08lx %08lx\n",
            TablePhys, Pte0[0], Pte0[1], Table[2], Table[3], Table[4094], Table[4095]);
    if (!(Pte0[0] & 1))
        goto Done;

    /* (c) PTE de 4 KB como las del driver: se copia dword1 (kind 0, apertura 3) y los 4 bits bajos de dword0. */
    for (k = 0; k < 0x10000; k++)
        Buf[k] = WV_RAM_PATTERN;
    BufPhys = MmGetPhysicalAddress(Buf);
    g_WvCopyChannelLost = FALSE;
    for (k = 0; k < 0x10000; k++)
        Buf[k] = WV_RAM_PATTERN;
    /* (d) VA 0x110800000 - 0x110000000 = 0x800000 = 2048 paginas de 4 KB: PTE 2048.., a 16 KB del inicio. */
    for (k = 0; k < 64; k++)
    {
        Table[(2048 + k) * 2] = (ULONG)(((BufPhys.QuadPart + (ULONGLONG)k * PAGE_SIZE) >> 8) & 0xFFFFFFF0) | (Pte0[0] & 0xF);
        Table[(2048 + k) * 2 + 1] = Pte0[1];
    }
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: buffer fisico 0x%llx; PTE 2048 = %08lx %08lx (desplazamiento en la tabla 0x4000)\n",
            (ULONGLONG)BufPhys.QuadPart, Table[4096], Table[4097]);

    RtlCopyMemory(RamTable, Table, 0x8000);
    RamTablePhys = MmGetPhysicalAddress(RamTable);

    /* La copia a la VRAM, con comprobacion de lo escrito. */
    DxgkIntProbeVramWrite(WV_RAM_TABLE_VRAM, Table, 0x2000);
    DxgkIntProbeVramRead(WV_RAM_TABLE_VRAM, Readback, 0x2000);
    for (k = 0, Bad = 0; k < 0x2000; k++)
        if (Readback[k] != Table[k])
            Bad++;
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: tabla escrita en la VRAM 0x%llx: %lu dwords distintos al releer de 8192 (PTE 2048 leida: %08lx %08lx)\n",
            WV_RAM_TABLE_VRAM, Bad, Readback[4096], Readback[4097]);

    /* Origen del control VRAM->VRAM, con patron. */
    for (k = 0; k < 0x1000; k++)
        Fill[k] = WV_RAM_PATTERN;
    for (k = 0; k < WV_RAM_SPAN / 0x4000; k++)
        DxgkIntProbeVramWrite(WV_RAM_SRC_PHYS + k * 0x4000, Fill, 0x1000);

    /*
     * A. CONTROL 0 por la PDE[34]: la tabla de 32 KB (ya con las PTE 2048.. hacia Buf) se apunta desde la PDE[34]
     *    (VRAM o RAM, tres variantes), se invalida la MMU y se manda el FILL DEL DRIVER (el unico comando que se
     *    ejecuta) a la VA 0x110800000 (hi 1, lo 0x10800000). Si el patron aparece en Buf, la GPU escribe en la RAM.
     */
    Touched = FALSE;
    FillVar = RTL_NUMBER_OF(Variants);
    for (Var = 0; Var < RTL_NUMBER_OF(Variants); Var++)
    {
        ULONG InRam = 0, RamOther = 0;

        if (!WvReviveChannel(Context, "antes del control 0 (PDE[34])"))
            break;
        if (Variants[Var].InRam)
            Pde1 = (ULONG)((RamTablePhys.QuadPart >> 8) & 0xFFFFFFF0) | Variants[Var].Flags;
        else
            Pde1 = (ULONG)((WV_RAM_TABLE_VRAM >> 8) & 0xFFFFFFF0) | Variants[Var].Flags;
        for (k = 0; k < 0x10000; k++)
            Buf[k] = WV_RAM_FILL;
        DxgkIntProbeVramWrite(Pdb + 34 * 8 + 4, &Pde1, 1);
        DxgkIntProbeMmuInvalidate(Pdb);
        WvDumpPde(Pdb, Variants[Var].Name);
        WvGpuReplayFillEx(Context, 0x10800000, 0x10800000, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x3C, 0x606, 1, 1, 0,
                          "control 0: Fill por la PDE[34]");
        for (k = 0; k < 0x10000; k++)
        {
            if (Buf[k] == 0x00CC77CC)
                InRam++;
            else if (Buf[k] != WV_RAM_FILL)
                RamOther++;
        }
        DPRINT1("DxgKrnl: wvidpn: CONTROL 0 [PDE[34], %s]: en la RAM %lu dwords con el patron y %lu otros -> %s\n",
                Variants[Var].Name, InRam, RamOther,
                InRam ? "*** LA GPU ESCRIBE EN LA RAM POR LA PDE[34] ***" : "el Fill no llego a la RAM");
        DxgkIntProbeVramWrite(Pdb + 34 * 8 + 4, &Old[1], 1);
        DxgkIntProbeMmuInvalidate(Pdb);
        WvReviveChannel(Context, "tras el control 0 (PDE[34])");
        if (InRam)
        {
            Touched = TRUE;
            if (FillVar == RTL_NUMBER_OF(Variants))
                FillVar = Var;
        }
    }
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: CONTROL 0 por la PDE[34] -> %s\n",
            Touched ? "LA GPU ESCRIBE EN LA RAM (la ruta de PTE de RAM funciona)" : "el Fill no llega a la RAM por ninguna variante");

    /* B-D. La plantilla de copia DEL DRIVER (20028098.. 200180c0 2186) sin PTE de RAM: VRAM->VRAM, VRAM->RAM fisica, RAM fisica->VRAM. */
    for (k = 0; k < 0x10000; k++)
        Buf[k] = WV_RAM_PATTERN;
    if (WvReviveChannel(Context, "antes de la plantilla"))
    {
        Copied = WvTplTry(Context, 0x50000000ull + WV_RAM_SRC_PHYS, 0, WV_RAM_DST_PHYS, 0, FALSE, Buf, 0x2186,
                          "B: VRAM VA -> VRAM fisica");
        DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: PLANTILLA B (VRAM->VRAM) -> %s\n", Copied ? "FUNCIONA" : "no copia");
        for (Mode = 1; Mode <= 2 && !g_WvCopyChannelLost; Mode++)
        {
            CHAR N2[64];

            _snprintf(N2, sizeof(N2), "C: VRAM VA -> RAM fisica modo %lu", Mode);
            Copied = WvTplTry(Context, 0x50000000ull + WV_RAM_SRC_PHYS, 0, (ULONGLONG)BufPhys.QuadPart, Mode, TRUE, Buf, 0x2186, N2);
            DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: PLANTILLA C modo %lu (VRAM->RAM fisica) -> %s\n", Mode,
                    Copied ? "*** LA GPU ESCRIBE EN LA RAM CON LA PLANTILLA ***" : "no copia");
            for (k = 0; k < 0x10000; k++)
                Buf[k] = WV_RAM_PATTERN;
        }
        for (Mode = 1; Mode <= 2 && !g_WvCopyChannelLost; Mode++)
        {
            CHAR N2[64];

            _snprintf(N2, sizeof(N2), "D: RAM fisica modo %lu -> VRAM fisica", Mode);
            Copied = WvTplTry(Context, (ULONGLONG)BufPhys.QuadPart, Mode, WV_RAM_DST_PHYS, 0, FALSE, Buf, 0x3186, N2);
            DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: PLANTILLA D modo %lu (RAM fisica->VRAM) -> %s\n", Mode,
                    Copied ? "*** LA GPU LEE LA RAM CON LA PLANTILLA ***" : "no copia");
        }

        /* E. Origen en la RAM por la PDE[34] (VA 0x110800000), destino VRAM fisica. */
        if (!g_WvCopyChannelLost && WvReviveChannel(Context, "antes de la plantilla E"))
        {
            Var = (FillVar < RTL_NUMBER_OF(Variants)) ? FillVar : 0;
            if (Variants[Var].InRam)
                Pde1 = (ULONG)((RamTablePhys.QuadPart >> 8) & 0xFFFFFFF0) | Variants[Var].Flags;
            else
                Pde1 = (ULONG)((WV_RAM_TABLE_VRAM >> 8) & 0xFFFFFFF0) | Variants[Var].Flags;
            for (k = 0; k < 0x10000; k++)
                Buf[k] = WV_RAM_PATTERN;
            DxgkIntProbeVramWrite(Pdb + 34 * 8 + 4, &Pde1, 1);
            DxgkIntProbeMmuInvalidate(Pdb);
            Copied = WvTplTry(Context, WV_APERTURE_VA_BASE + 0x800000, 0, WV_RAM_DST_PHYS, 0, FALSE, Buf, 0x2186,
                              "E: RAM por la PDE[34] -> VRAM fisica");
            DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: PLANTILLA E (%s) -> %s\n", Variants[Var].Name,
                    Copied ? "*** LA GPU LEE LA RAM POR LA PDE[34] ***" : "no copia");
            /*
             * G/H (10.57): copia VIRTUAL -> VIRTUAL con el launch del Fill sin REMAP (0x186 / 0x386 multilinea), que es el
             * camino que SI funciona para escribir (Fill: destino virtual por PDE[10]/PDE[34]). Los launch con DST_TYPE
             * fisico (0x2186/0x3186) no copian ni VRAM->VRAM (B), asi que el fallo puede ser el modo fisico, no la RAM.
             *   G: origen RAM (PDE[34], VA 0x110800000) -> destino VRAM por la ventana (VA 0x50700000)
             *   H: origen VRAM (VA 0x50800000)          -> destino RAM (PDE[34], VA 0x110800000)
             */
            {
                static const ULONG Launches[] = { 0x186, 0x386 };
                ULONG li;

                for (li = 0; li < RTL_NUMBER_OF(Launches) && !g_WvCopyChannelLost; li++)
                {
                    CHAR N3[64];

                    if (!WvReviveChannel(Context, "antes de la copia virtual"))
                        break;
                    for (k = 0; k < 0x10000; k++)
                        Buf[k] = WV_RAM_PATTERN;
                    _snprintf(N3, sizeof(N3), "G: RAM VA -> VRAM VA launch 0x%lx", Launches[li]);
                    Copied = WvTplTry(Context, WV_APERTURE_VA_BASE + 0x800000, 0, 0x50000000ull + WV_RAM_DST_PHYS, 0,
                                      FALSE, Buf, Launches[li], N3);
                    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: COPIA VIRTUAL G launch 0x%lx (RAM->VRAM) -> %s\n", Launches[li],
                            Copied ? "*** LA GPU LEE LA RAM ***" : "no copia");
                    if (Copied)
                        break;
                    if (g_WvCopyChannelLost || !WvReviveChannel(Context, "antes de la copia virtual H"))
                        break;
                    for (k = 0; k < 0x10000; k++)
                        Buf[k] = WV_RAM_FILL;
                    _snprintf(N3, sizeof(N3), "H: VRAM VA -> RAM VA launch 0x%lx", Launches[li]);
                    Copied = WvTplTry(Context, 0x50000000ull + WV_RAM_SRC_PHYS, 0, WV_APERTURE_VA_BASE + 0x800000, 0,
                                      TRUE, Buf, Launches[li], N3);
                    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: COPIA VIRTUAL H launch 0x%lx (VRAM->RAM) -> %s\n", Launches[li],
                            Copied ? "*** LA GPU COPIA HACIA LA RAM ***" : "no copia");
                    if (Copied)
                        break;
                }
            }
            DxgkIntProbeVramWrite(Pdb + 34 * 8 + 4, &Old[1], 1);
            DxgkIntProbeMmuInvalidate(Pdb);
            WvReviveChannel(Context, "tras la plantilla E");
        }
    }
    /*
     * F. (10.56) CONTROL 0 por la PDE[10], AL FINAL: una PTE con el kind incoherente con el tamano de la tabla deja el
     *    MMU fatal (log 18:37: 0xC1D00020), asi que va despues de todos los demas experimentos. Solo variantes COHERENTES:
     *    tabla pequena (4 KB): dword1 = 7 / 5 (kind 0); tabla grande (128 KB, kind 0xFE): dword1 = 0xFE0 / 0xFE7 / 0xFE5,
     *    con la fisica alineada a 128 KB (pfn multiplo de 0x20). Se para en la primera que funciona.
     */
    {
        static const ULONG VarSmall[] = { 7, 5 };
        static const ULONG VarLarge[] = { 0xFE0, 0xFE7, 0xFE5 };
        ULONG Off = (ULONG)((0x20000 - (BufPhys.QuadPart & 0x1FFFF)) & 0x1FFFF);
        BOOLEAN Worked = FALSE;
        ULONG v;

        Pde1 = 0;
        DxgkIntProbeVramRead(Pdb + 10 * 8 + 4, &Pde1, 1);
        if (Pde1 & 1)
            for (v = 0; v < RTL_NUMBER_OF(VarSmall) && !Worked; v++)
                Worked = WvFillToRamPte(Context, Pdb, Buf, BufPhys.QuadPart, Pte0[0], VarSmall[v], FALSE,
                                        (ULONGLONG)(Pde1 & 0xFFFFFFF0) << 8, 0x1000, 32, "PDE[10] tabla pequena");
        for (v = 0; v < RTL_NUMBER_OF(VarLarge) && !Worked; v++)
            Worked = WvFillToRamPte(Context, Pdb, Buf + Off / 4, BufPhys.QuadPart + Off, Pte0[0], VarLarge[v], FALSE,
                                    0x7fc27000ull, 0x20000, 1, "PDE[10] tabla grande 0x7fc27000");
        DPRINT1("DxgKrnl: wvidpn: CONTROL 0 por la PDE[10] (al final) -> %s\n",
                Worked ? "*** LA GPU ESCRIBE EN LA RAM POR UNA PTE NUESTRA ***" : "no funciona");
    }
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: fin de las pruebas con la plantilla del driver%s. El escritorio se presenta con la CPU (sombra -> VRAM por PRAMIN)\n",
            g_WvCopyChannelLost ? " (el canal murio y no revive)" : "");

#if WV_TRY_OLD_COPY
    /* Los controles 1 y 2 y las variantes con NUESTRO comando de copia (WvGpuNvCopy): mata el canal en el primer intento
     * (log 18:06), asi que quedan desactivados (-DWV_TRY_OLD_COPY=1 los reactiva). */
    Touched = WvCopyNodeScan(Context, 0x50000000ull + WV_RAM_SRC_PHYS) >= 0;
    DPRINT1("DxgKrnl: wvidpn: GPU lee RAM: CONTROL 1 -> %s\n", Touched ? "funciona" : "descartado");
    WvReviveChannel(Context, "tras el control 1");
    if (Touched)
    {
        Touched = WvRamCopyTry(Context, WV_APERTURE_VA_BASE, "control 2: RAM por la PDE[34] original (VA 0x110000000)");
        WvReviveChannel(Context, "tras el control 2");
    }
#endif

    WvDumpPde(Pdb, "DESPUES (restaurada)");

Done:
    if (Table)
        ExFreePoolWithTag(Table, WV_TAG);
    if (Readback)
        ExFreePoolWithTag(Readback, WV_TAG);
    if (Buf)
        MmFreeContiguousMemory(Buf);
    if (RamTable)
        MmFreeContiguousMemory(RamTable);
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
                g_WvPresentNode = PArg.NodeOrdinal;
                g_WvNodeCtx[7] = PArg.hContext;     /* ranura 7 = contexto KERNEL (Flags 0, sin datos privados) */
                break;
            }
        }
    }

    /*
     * 2. Preparacion de la GPU (estado final, 10.42).
     *
     * El buffer de paginacion va en la apertura (segmento 1, direccion 0). El Fill de 4 MB y el Fill
     * del driver los construye BuildPagingBuffer del miniport: al enviarlos, la tabla de PTE del
     * driver (192 bytes, PDE[10]) se escribe por PRAMIN y se guarda (g_WvSavedPte) para poder
     * reaplicarla. Con eso la GPU alcanza la VRAM fisica 0x300000..0x5FFFFF y el canario
     * (WvCanary/WvReviveChannel) puede comprobar y reanimar el canal.
     */
    if (!g_WvPaging.Mdl)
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
                ULONG Res;

                /* Fill de 4 MB del driver: deja la tabla de PTE del driver escrita y guardada. */
                RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
                RtlZeroMemory(&Arg, sizeof(Arg));
                Arg.Operation = WV_OP_FILL;
                Arg.Fill.hAllocation = hPrimary;
                Arg.Fill.FillSize = WV_PROBE_VRAM_SIZE;
                Arg.Fill.FillPattern = 0x00ABCDEF;
                Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
                Arg.Fill.Destination.SegmentAddress = 0x300000;

                DPRINT1("DxgKrnl: wvidpn: ===== GPU: Fill de 4 MB del driver en la VRAM fisica 0x300000 =====\n");
                Status = WvBuildAndSubmit(Context, &Arg, "relleno por la GPU");

                /*
                 * Fill del driver (patron 00AA55AA, contexto de paginacion nodo 6): comprueba que la
                 * GPU ejecuta y deja el canal enlazado al objeto de copia. Los envios van SOLO con el
                 * contexto de paginacion: el nodo 0 (presentacion) mata nvlddmkm.
                 */
                g_WvPrimaryForExp = hPrimary;
                Res = WvDriverFillExperiment(Context, hPrimary, "fill del driver (paginacion)");
                DPRINT1("DxgKrnl: wvidpn: Fill del driver: la fisica 0x300000 vale %08lx (esperado 00aa55aa; paginacion %p, nodo %lu)\n",
                        Res, g_WvPaging.hContext, g_WvPaging.Node);
                if (Res == 0x00AA55AA)
                {
                    g_WvGpuReachable = TRUE;
                    WvEnlargeVram(Context);
                }
                else
                    DPRINT1("DxgKrnl: wvidpn: la GPU NO ejecuta el Fill del driver: el scanout se queda en 0x0 (respaldo por CPU)\n");
            }
        }
    }

    /*
     * 3. Presentacion (10.42, estado final).
     *
     * - La GPU presenta: el scanout esta en la VRAM fisica g_WvScanoutBase (0x300000).
     * - La CPU prepara la superficie (via C): copia la sombra a la VRAM por PRAMIN con el swizzle de
     *   la base 0x300000; solo los bloques de 8 KB que cambian, y refresco completo en la pasada 8 y
     *   cada 512.
     * - Respaldo: si el scanout no se puede mover (la GPU no llega a la VRAM) el blit por CPU va a la
     *   primaria 0x0, que se ve bien.
     */
    if (g_WvShadow && g_WvFront && g_WvPaging.hContext)
    {
        ULONG Tick = 0;
        ULONG Total = 0;
        ULONGLONG ScanBase = 0;

        if (g_WvMoveScanout && g_WvGpuReachable && hPrimary && WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceAddress))
        {
            WV_ARG_SETVIDPNSOURCEADDRESS Move;
            NTSTATUS MoveStatus;
            ULONG Seen;

            /*
             * Canario: esta mapeada la base del scanout (VA == fisica + 0x50000000)? Tabla del driver
             * reaplicada y Fill de 128x128 (con Height=1 el Fill no tocaba el primer dword).
             */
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

            if (g_WvScanoutMapped)
            {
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
            }
        }

        DPRINT1("DxgKrnl: wvidpn: PRESENTACION: la sombra %p (%lux%lu) se copia a la VRAM por PRAMIN (via C), scanout en 0x%llx%s\n",
                g_WvShadow, Width, Height, ScanBase, ScanBase ? " (la GPU presenta desde ahi)" : " (respaldo: primaria 0x0)");

        for (;;)
        {
            LARGE_INTEGER Pause;
            ULONG Written;

            /* Refresco completo periodico (por si algo ensucio la VRAM). */
            if (Tick == 8 || (Tick % 512) == 511)
                RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);

            /* Solo los bloques de 8 KB que cambian respecto a g_WvFront (la cache de lo ya escrito). */
            Written = DxgkIntProbeVramBlit(ScanBase, g_WvShadow, g_WvFront, Width, Height, Width);
            Total += Written;

            if (Tick < 4 || (Tick % 512) == 0)
            {
                DPRINT1("DxgKrnl: wvidpn: presentacion: pasada %lu, %lu bloques ahora, %lu en total, win32k %s\n",
                        Tick, Written, Total, g_WvShadowTaken ? "dibuja en la sombra" : "no ha pedido la sombra");
                /* Centinela: primer y ultimo pixel de la sombra frente a lo que hay en la VRAM (layout esperado). */
                {
                    ULONG OffFirst =
                        DxgkIntProbeExpectedOffset((ULONG)ScanBase, 0, 0, Width, Height);
                    ULONG OffLast =
                        DxgkIntProbeExpectedOffset((ULONG)ScanBase, Width - 1, Height - 1, Width, Height);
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
            /* Punto 2 (una vez, con el escritorio ya presentado): que la GPU lea la RAM. */
            if (Tick == 40)
                WvGpuReadRamExperiment(Context);

            Tick++;

            Pause.QuadPart = -300000;   /* 30 ms */
            KeDelayExecutionThread(KernelMode, FALSE, &Pause);
        }
    }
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


