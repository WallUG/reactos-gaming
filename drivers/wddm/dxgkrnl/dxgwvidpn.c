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
#include <debug.h>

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
static PVOID g_WvRealVidPn = NULL;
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
 * Layout real de WDDM 1.3. El driver lee los offsets 0x08, 0x10 y 0x14
 * de este argumento (comprobado desensamblando su rutina de commit,
 * RVA 0x69D8E7), asi que si el argumento se queda corto lee basura y el
 * commit falla con STATUS_NO_MEMORY.
 */
typedef struct _WV_ARG_COMMITVIDPN
{
    PVOID hFunctionalVidPn;       /* 0x00 */
    ULONG AffectedVidPnSourceId;   /* 0x04 */
    PVOID pPath;                   /* 0x08 */
    PVOID Field08;                 /* 0x0C */
    PVOID Field10;                 /* 0x10 */
    PVOID Field14;                 /* 0x14 */
    ULONG Field18;                 /* 0x18 */
    ULONG Field1C;                 /* 0x1C */
} WV_ARG_COMMITVIDPN;
#include <poppack.h>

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
     * 5. La superficie, antes del commit.
     *
     * El orden es el de Windows: primero la asignacion (que crea el
     * driver), luego SetVidPnSourceAddress (que le dice donde esta) y
     * despues el commit (que aplica la topologia). Al reves, el driver
     * encuentra que no hay superficie y el commit devuelve
     * STATUS_NO_MEMORY.
     */
    {
        RtlZeroMemory(&Allocation, sizeof(Allocation));
        DxgkIntProbeCreatePrimarySurface(Context, &Allocation);

        if (!Allocation.hAllocation)
        {
            DPRINT1("DxgKrnl: wvidpn: no hay superficie primaria: no se hace commit\n");
            return;
        }

        /*
         * 6. El source address: esto es lo que enciende la salida. La
         * direccion es la del segmento de video que dio el driver en
         * DxgkDdiQueryAdapterInfo. Como no se sabe cual de las del
         * volcado es la buena, se prueban varias.
         */
        {
            static const ULONGLONG Bases[] =
            {
                0xF0048000ULL,   /* lo que devolvio QUERYSEGMENT */
                0xF0006A7CULL,   /* la otra direccion del volcado */
                0xF006A700ULL,
                0x78000000ULL,
            };
            ULONG Attempt;

            for (Attempt = 0; Attempt < RTL_NUMBER_OF(Bases); Attempt++)
            {
                DXGK_VIDEO_SOURCE_ADDRESS SourceAddress;
                DXGKARG_SETVIDPNSOURCEADDRESS SourceArg;

                RtlZeroMemory(&SourceAddress, sizeof(SourceAddress));
                SourceAddress.AddressType = DXGK_VIDEO_SOURCE_ADDRESS_TYPE_SEGMENT;
                SourceAddress.ContextID = 0;
                SourceAddress.CompensationOffset = 0;
                SourceAddress.PhysicalAddress.LowPart = (ULONG)Bases[Attempt];
                SourceAddress.PhysicalAddress.HighPart = (ULONG)(Bases[Attempt] >> 32);
                SourceAddress.SegmentId = 0;
                SourceAddress.SizePitchInformation = Width * 4;

                RtlZeroMemory(&SourceArg, sizeof(SourceArg));
                SourceArg.VidPnSourceId = 0;
                SourceArg.PrimarySegment = 0;
                SourceArg.PrimaryAddress.LowPart = (ULONG)Bases[Attempt];
                SourceArg.PrimaryAddress.HighPart = (ULONG)(Bases[Attempt] >> 32);
                SourceArg.hAllocation = Allocation.hAllocation;
                SourceArg.ContextCount = 0;

                DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress %lu: direccion 0x%llx, handle %p\n",
                        Attempt, (ULONGLONG)Bases[Attempt], Allocation.hAllocation);

                if (WvInMiniport(SetSourceAddress))
                    Status = SetSourceAddress(Context, &SourceArg);
                else
                    Status = STATUS_NOT_SUPPORTED;

                DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress %lu -> 0x%lx\n",
                        Attempt, (ULONG)Status);
            }
        }
    }

    /*
     * 7. El commit, con el VidPn en el layout real de WDDM.
     *
     * El miniport resuelve el hFunctionalVidPn con DxgkCbGetHandleData y
     * de ahi lee la fuente: DXGK_VIDPN_SOURCE_PRIMARY.pSourceAddress, que
     * es un puntero a DXGK_VIDEO_SOURCE_ADDRESS. Sin eso el driver no
     * tiene direccion que escanear, no reprograma el CRTC y no hay senal.
     *
     * La direccion es la base del segmento 0, que es lo que devolvio el
     * driver en DxgkDdiQueryAdapterInfo (QUERYSEGMENT).
     */
    {
        D3DKMDT_VIDEO_SIGNAL_INFO *Signal =
            &VidPn->Target->Modes[VidPn->Target->Pinned].VideoSignalInfo;

        /*
         * El miniport resuelve el hFunctionalVidPn con
         * DxgkCbGetHandleData y de ahi lee la fuente:
         * DXGK_VIDPN_SOURCE_PRIMARY.pSourceAddress, un puntero a
         * DXGK_VIDEO_SOURCE_ADDRESS. Sin eso el driver no tiene direccion
         * que escanear, no reprograma el CRTC y no hay senal.
         *
         * La direccion exacta del segmento no se sabe: el descriptor que
         * devuelve el driver no coincide con el layout de Windows, asi que
         * en vez de adivinar se prueban varias, cada una en su propio
         * commit, y el probe del CRTC dice cual ha servido. Los commits
         * son baratos: el driver los acepta.
         */
        static const ULONGLONG Bases[] =
        {
            0xF0048000ULL,   /* lo que devolvio QUERYSEGMENT */
            0xF0006A7CULL,   /* la otra direccion del volcado */
            0xF006A700ULL,
            0x78000000ULL,
        };
        ULONG Attempt;

        for (Attempt = 0; Attempt < RTL_NUMBER_OF(Bases); Attempt++)
        {
            static DXGK_VIDEO_SOURCE_ADDRESS SourceAddress;
            static DXGK_VIDPN_WDDM RealVidPn;

            RtlZeroMemory(&SourceAddress, sizeof(SourceAddress));
            SourceAddress.AddressType = DXGK_VIDEO_SOURCE_ADDRESS_TYPE_SEGMENT;
            SourceAddress.ContextID = 0;
            SourceAddress.CompensationOffset = 0;
            SourceAddress.PhysicalAddress.LowPart = (ULONG)Bases[Attempt];
                    SourceAddress.PhysicalAddress.HighPart = (ULONG)(Bases[Attempt] >> 32);
            SourceAddress.SegmentId = 0;
            SourceAddress.SizePitchInformation = Width * 4;

            RtlZeroMemory(&RealVidPn, sizeof(RealVidPn));
            RealVidPn.Source.Primary.VidPnSourceId = 0;
            RealVidPn.Source.Primary.pSourceAddress = &SourceAddress;
            RealVidPn.Target.VidPnTargetId = TargetId;
            RealVidPn.Target.DesktopTargetID.DetailedTiming = *Signal;
            RealVidPn.Path.VidPnSourceId = 0;
            RealVidPn.Path.VidPnTargetId = TargetId;
            RealVidPn.Path.Source.Primary.VidPnSourceId = 0;
            RealVidPn.Path.Source.Primary.pSourceAddress = &SourceAddress;
            RealVidPn.Path.Target.VidPnTargetId = TargetId;
            RealVidPn.Path.Target.DesktopTargetID.DetailedTiming = *Signal;

            g_WvRealVidPn = &RealVidPn;

            /*
             * hFunctionalVidPn es un puntero directo, no un handle: el
             * driver no llama a DxgkCbGetHandleData para resolverlo (se
             * comprobo en el log), lo lee tal cual.
             *
             * Y lo que lee es el VidPn COMPLETO, no solo el path: la
             * rutina del driver que falla (RVA 0xCFCA) lee el offset
             * 0x48, que en DXGK_VIDPN es Path.Target. Y el crash del 14
             * de noviembre 19:27 era [ecx+4] con ecx = &VidPn.Source,
             * seguido de [pSourceAddress+0x14].
             */
            CommitArg.hFunctionalVidPn = (PVOID)&RealVidPn;
            CommitArg.AffectedVidPnSourceId = 0;
            CommitArg.pPath = &RealVidPn.Path;
            CommitArg.Field08 = &RealVidPn.Path;
            CommitArg.Field10 = &RealVidPn.Path;
            CommitArg.Field14 = &SourceAddress;
            CommitArg.Field18 = 0;
            CommitArg.Field1C = 0;

            DPRINT1("DxgKrnl: TAMANO source address = %lu, offset phys %lu, offset seg %lu\n",
        (ULONG)sizeof(DXGK_VIDEO_SOURCE_ADDRESS),
        (ULONG)offsetof(DXGK_VIDEO_SOURCE_ADDRESS, PhysicalAddress),
        (ULONG)offsetof(DXGK_VIDEO_SOURCE_ADDRESS, SegmentId));
    DPRINT1("DxgKrnl: wvidpn: commit %lu: handle %p, direccion 0x%llx, segmento %lu, pitch %lu\n",
                    Attempt, CommitArg.hFunctionalVidPn,
                    (ULONGLONG)(((ULONGLONG)SourceAddress.PhysicalAddress.HighPart << 32) | SourceAddress.PhysicalAddress.LowPart),
                    SourceAddress.SegmentId,
                    SourceAddress.SizePitchInformation);

            DPRINT1("DxgKrnl: wvidpn: CommitVidPn (real) %lu...\n", Attempt);
            Status = Commit(Context, &CommitArg);
            DPRINT1("DxgKrnl: wvidpn: CommitVidPn (real) %lu -> 0x%lx\n", Attempt, (ULONG)Status);

            DxgkIntProbeHardware("despues del commit real");

            /*
             * Y despues, la direccion de la superficie. En Windows el
             * orden es commit -> SetVidPnSourceAddress: el commit
             * establece la topologia y despues se le dice al driver
             * donde esta la fuente de esa topologia.
             */
            if (NT_SUCCESS(Status) && WvInMiniport(SetSourceAddress))
            {
                DXGKARG_SETVIDPNSOURCEADDRESS SourceArg;

                RtlZeroMemory(&SourceArg, sizeof(SourceArg));
                SourceArg.VidPnSourceId = 0;
                SourceArg.PrimarySegment = 0;
                SourceArg.PrimaryAddress.LowPart = (ULONG)Bases[Attempt];
                SourceArg.PrimaryAddress.HighPart = (ULONG)(Bases[Attempt] >> 32);
                SourceArg.hAllocation = Allocation.hAllocation;
                SourceArg.ContextCount = 0;

                DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress (tras commit) %lu: direccion 0x%llx\n",
                        Attempt, (ULONGLONG)Bases[Attempt]);

                Status = SetSourceAddress(Context, &SourceArg);
                DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress (tras commit) %lu -> 0x%lx\n",
                        Attempt, (ULONG)Status);

                DxgkIntProbeHardware("despues del source address");
            }
        }
    }

    DPRINT1("DxgKrnl: wvidpn: CommitVidPn...\n");
    Status = Commit(Context, &CommitArg);
    DPRINT1("DxgKrnl: wvidpn: CommitVidPn -> 0x%lx\n", (ULONG)Status);
    if (!NT_SUCCESS(Status))
        return;

    DxgkIntProbeHardware("tras el commit");

    /*
     * 6. La fuente, visible. En Windows va despues de darle la direccion
     * de la primaria (DxgkDdiSetVidPnSourceAddress); aqui todavia no hay
     * primaria, asi que lo que se vea no esta definido. Es el paso que
     * enciende la salida.
     */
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
