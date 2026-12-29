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
static PVOID g_WvPrimaryForExp;
static ULONG g_WvPrimarySize;
static PVOID g_WvPrimaryPrivateData;
static ULONG g_WvPrimaryPrivateSize;
/* 10.32: VA REAL de la apertura (PDE[34] del PDB, tabla 0xbd1000 en RAM): 0x1_1000_0000 + desplazamiento del segmento 1. */
/* Contexto de presentacion (no de sistema), aparte del de paginacion. */
static PVOID g_WvPresentContext;
static ULONG g_WvPresentNode;
static ULONG g_WvPresentDmaSize;
static ULONG g_WvPresentPrivateSize;
static ULONG g_WvPresentAllocationListSize;
static ULONG g_WvPresentPatchListSize;
static DXGKRNL_CONTEXT_ENTRY g_WvPresent;
static KMUTEX g_WvSceneMutex;
static volatile LONG g_WvSceneMutexState;
static DXGKRNL_ALLOCATION_ENTRY g_WvShadowAllocation;
static BOOLEAN g_WvShadowGpuReady;
static BOOLEAN g_WvShadowGpuBlocked;
#define WV_APPLICATION_CONTEXT_SLOTS 16
#define WV_APPLICATION_MAX_SUBRECTS  32
typedef struct _WV_APP_CLIP_SLOT {
    D3DKMT_HANDLE hContext;
    ULONG_PTR hWindow;
    ULONG RectCount;
    RECT Rects[WV_APPLICATION_MAX_SUBRECTS];
} WV_APP_CLIP_SLOT;
static WV_APP_CLIP_SLOT g_WvApplicationSlots[WV_APPLICATION_CONTEXT_SLOTS];
static ULONG g_WvApplicationContextCount;
static KMUTEX g_WvApplicationMutex;
static volatile LONG g_WvApplicationMutexState;
static PULONG g_WvFront;
static ULONG g_WvShadowWidth;
static ULONG g_WvShadowHeight;
static ULONG g_WvShadowPitch;
static ULONG g_WvShadowFrequency = 60;
static BOOLEAN g_WvShadowTaken;
static VOID WvLockScene(VOID);
static KEVENT g_WvModesetEvent;
static KEVENT g_WvShadowChangeEvent;
static volatile LONG g_WvModesetPending;
static volatile LONG g_WvModesetStop;
static volatile LONG g_WvModesetInProgress;
static volatile NTSTATUS g_WvModesetFailStatus = STATUS_SUCCESS;
static ULONG g_WvShadowGeneration;
static VOID WvEnsurePointerWorkInitialized(VOID);

/* Preparacion de la GPU (apertura, Fill del driver, tabla de PTE): imprescindible para el scanout en 0x300000 */

#define WV_TAG 'vwED'

/* Estados "informativos" de Windows que el miniport espera */
#define WV_STATUS_MODE_NOT_PINNED        ((NTSTATUS)0x401E0307L)
#define WV_STATUS_DATASET_IS_EMPTY       ((NTSTATUS)0x401E034BL)
#define WV_STATUS_NO_MORE_ELEMENTS       ((NTSTATUS)0x401E034CL)

C_ASSERT(sizeof(D3DKMDT_VIDPN_SOURCE_MODE) == 40);
#if defined(_AMD64_)
C_ASSERT(sizeof(D3DKMDT_VIDEO_SIGNAL_INFO) == 56);
C_ASSERT(sizeof(D3DKMDT_VIDPN_TARGET_MODE) == 72);
#else
C_ASSERT(sizeof(D3DKMDT_VIDEO_SIGNAL_INFO) == 44);
C_ASSERT(sizeof(D3DKMDT_VIDPN_TARGET_MODE) == 52);
#endif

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
    /* La lista se publica desde ChooseInitialMode. Crear aqui los modos de
     * emergencia podia sobrescribirla mientras el miniport la estaba llenando. */
    *ppInterface = &g_WvMonitorInterface;
    return STATUS_SUCCESS;
}

/* ---- La secuencia ------------------------------------------------------- */

typedef NTSTATUS (NTAPI *WV_DDI)(PVOID Context, PVOID Argument);

#if !defined(_AMD64_)
#include <pshpack4.h>
#endif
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
#define WV_PRIMARY_ADDRESS                    0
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
 * Cursor por hardware WDDM (DxgkDdiSetPointerShape / DxgkDdiSetPointerPosition).
 *
 * Los structs de sdk/include/ddk/d3dkmddi.h no coinciden con el ABI de
 * Windows x86 (pPixels / VidPnSourceId / XHot / YHot desplazados), asi que
 * declaramos aqui el layout exacto de WDDM 1.0+ con C_ASSERT.
 */
#if !defined(_AMD64_)
#include <pshpack4.h>
#endif
typedef struct _WV_ARG_SETPOINTERSHAPE
{
    ULONG Flags;          /* 0x00: bit0=Monochrome, bit1=Color, bit2=MaskedColor */
    UINT Width;           /* 0x04 */
    UINT Height;          /* 0x08 */
    UINT Pitch;           /* 0x0C */
    UINT VidPnSourceId;   /* 0x10 */
    const VOID *pPixels;  /* 0x14 */
    UINT XHot;            /* 0x18 */
    UINT YHot;            /* 0x1C */
} WV_ARG_SETPOINTERSHAPE;

typedef struct _WV_ARG_SETPOINTERPOSITION
{
    UINT VidPnSourceId;   /* 0x00 */
    INT X;                /* 0x04 */
    INT Y;                /* 0x08 */
    ULONG Flags;          /* 0x0C: bit0=Visible */
} WV_ARG_SETPOINTERPOSITION;
#if !defined(_AMD64_)
#include <poppack.h>
#endif

#if defined(_AMD64_)
C_ASSERT(sizeof(WV_ARG_SETPOINTERSHAPE) == 0x28);
#else
C_ASSERT(sizeof(WV_ARG_SETPOINTERSHAPE) == 0x20);
#endif
C_ASSERT(sizeof(WV_ARG_SETPOINTERPOSITION) == 0x10);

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
#if !defined(_AMD64_)
#include <poppack.h>
#endif

#if defined(_AMD64_)
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, PrimaryAddress) == 0x08);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, hAllocation) == 0x10);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, Context) == 0x20);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, Flags) == 0x228);
C_ASSERT(sizeof(WV_ARG_SETVIDPNSOURCEADDRESS) == 0x230);
C_ASSERT(FIELD_OFFSET(WV_ARG_COMMITVIDPN, hPrimaryAllocation) == 0x10);
C_ASSERT(sizeof(WV_ARG_COMMITVIDPN) == 0x20);
#else
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, PrimaryAddress) == 0x08);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, hAllocation) == 0x10);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, Context) == 0x18);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, Flags) == 0x11C);
C_ASSERT(sizeof(WV_ARG_SETVIDPNSOURCEADDRESS) == 0x124);
C_ASSERT(FIELD_OFFSET(WV_ARG_COMMITVIDPN, hPrimaryAllocation) == 0x0C);
C_ASSERT(sizeof(WV_ARG_COMMITVIDPN) == 0x14);
#endif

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
NTSTATUS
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

ULONG
DxgkIntWvGetMonitorModeCount(VOID)
{
    return g_WvMonitorModeCount;
}

BOOLEAN
DxgkIntWvGetMonitorMode(
    _In_ ULONG Index,
    _Out_ PULONG Width,
    _Out_ PULONG Height,
    _Out_ PULONG RefreshNumerator,
    _Out_ PULONG RefreshDenominator)
{
    D3DKMDT_VIDEO_SIGNAL_INFO *Signal;

    if (Index >= DxgkIntWvGetMonitorModeCount() ||
        !Width || !Height || !RefreshNumerator || !RefreshDenominator)
    {
        return FALSE;
    }

    Signal = &g_WvMonitorModes[Index].VideoSignalInfo;
    *Width = Signal->ActiveSize.cx;
    *Height = Signal->ActiveSize.cy;
    *RefreshNumerator = Signal->VSyncFreq.Numerator;
    *RefreshDenominator = Signal->VSyncFreq.Denominator;
    return TRUE;
}

static
NTSTATUS
WvReadRegistryDword(
    _In_ HANDLE Key,
    _In_ PCWSTR ValueName,
    _Out_ PULONG Value)
{
    UCHAR InfoBuffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION Info = (PKEY_VALUE_PARTIAL_INFORMATION)InfoBuffer;
    UNICODE_STRING Name;
    ULONG ResultLength = 0;
    NTSTATUS Status;

    RtlInitUnicodeString(&Name, ValueName);
    Status = ZwQueryValueKey(Key, &Name, KeyValuePartialInformation,
                             Info, sizeof(InfoBuffer), &ResultLength);
    if (!NT_SUCCESS(Status))
        return Status;
    if (Info->Type != REG_DWORD || Info->DataLength != sizeof(ULONG))
        return STATUS_OBJECT_TYPE_MISMATCH;

    *Value = *(PULONG)Info->Data;
    return STATUS_SUCCESS;
}

static
HANDLE
WvOpenDisplaySettingsKey(VOID)
{
    static const WCHAR DeviceMapPath[] =
        L"\\Registry\\Machine\\HARDWARE\\DEVICEMAP\\VIDEO";
    static const WCHAR Video0Name[] = L"\\Device\\Video0";
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    HANDLE DeviceMap = NULL, Settings = NULL;
    PKEY_VALUE_PARTIAL_INFORMATION Info = NULL;
    NTSTATUS Status;
    ULONG InfoSize = 1024, ResultLength = 0;

    RtlInitUnicodeString(&Name, DeviceMapPath);
    InitializeObjectAttributes(&Attributes, &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    Status = ZwOpenKey(&DeviceMap, KEY_READ, &Attributes);
    if (!NT_SUCCESS(Status))
        return NULL;

    Info = ExAllocatePoolWithTag(PagedPool, InfoSize, WV_TAG);
    if (!Info)
        goto Cleanup;
    RtlZeroMemory(Info, InfoSize);

    RtlInitUnicodeString(&Name, Video0Name);
    Status = ZwQueryValueKey(DeviceMap, &Name, KeyValuePartialInformation,
                             Info, InfoSize, &ResultLength);
    if (!NT_SUCCESS(Status) ||
        (Info->Type != REG_SZ && Info->Type != REG_EXPAND_SZ) ||
        Info->DataLength < sizeof(WCHAR) ||
        Info->DataLength >= InfoSize - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data))
    {
        goto Cleanup;
    }

    RtlInitUnicodeString(&Name, (PWSTR)Info->Data);
    InitializeObjectAttributes(&Attributes, &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    Status = ZwOpenKey(&Settings, KEY_READ, &Attributes);
    if (!NT_SUCCESS(Status))
        Settings = NULL;

Cleanup:
    if (Info)
        ExFreePoolWithTag(Info, WV_TAG);
    ZwClose(DeviceMap);
    return Settings;
}

static
BOOLEAN
WvQueryPersistedMode(
    _Out_ PULONG Width,
    _Out_ PULONG Height)
{
    HANDLE Key;
    ULONG Selected = 0, SavedWidth = 0, SavedHeight = 0;
    BOOLEAN Found = FALSE;

    Key = WvOpenDisplaySettingsKey();
    if (!Key)
        return FALSE;

    if (NT_SUCCESS(WvReadRegistryDword(Key, L"DefaultSettings.UserSelected", &Selected)) &&
        Selected == 1 &&
        NT_SUCCESS(WvReadRegistryDword(Key, L"DefaultSettings.XResolution", &SavedWidth)) &&
        NT_SUCCESS(WvReadRegistryDword(Key, L"DefaultSettings.YResolution", &SavedHeight)) &&
        SavedWidth && SavedHeight)
    {
        *Width = SavedWidth;
        *Height = SavedHeight;
        Found = TRUE;
    }

    ZwClose(Key);
    return Found;
}

NTSTATUS
DxgkIntWvChooseInitialMode(
    _In_ PVOID Context,
    _In_ ULONG TargetId,
    _Out_ PULONG Width,
    _Out_ PULONG Height)
{
    WV_DDI Recommend = (WV_DDI)g_MiniportInitData.DxgkDdiRecommendMonitorModes;
    DXGKARG_RECOMMENDMONITORMODES Arg;
    NTSTATUS Status = STATUS_NOT_SUPPORTED;
    ULONG Index, Best = 0;
    ULONG SavedWidth = 0, SavedHeight = 0;

    if (!Width || !Height)
        return STATUS_INVALID_PARAMETER;

    /* Empezar vacio: los modos del monitor los aporta el miniport. Si no
     * puede recomendar ninguno, se restauran los tiempos de emergencia. */
    g_WvMonitorModeCount = 0;
    if (WvInMiniport(Recommend))
    {
        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.VideoPresentTargetId = TargetId;
        Arg.hMonitorSourceModeSet = (D3DKMDT_HMONITORSOURCEMODESET)&g_WvMonitorModes[0];
        Arg.pMonitorSourceModeSetInterface = &g_WvMonitorModeInterface;
        Status = Recommend(Context, &Arg);
        DPRINT1("DxgKrnl: wvidpn: RecommendMonitorModes target=0x%lx -> 0x%lx, %lu modos\n",
                TargetId, (ULONG)Status, g_WvMonitorModeCount);
    }

    if (!NT_SUCCESS(Status) || !g_WvMonitorModeCount)
        WvBuildMonitorModes();
    if (!g_WvMonitorModeCount)
        return STATUS_DEVICE_NOT_READY;

    for (Index = 0; Index < g_WvMonitorModeCount; Index++)
    {
        if (g_WvMonitorModes[Index].Preference == D3DKMDT_MP_PREFERRED)
        {
            Best = Index;
            break;
        }
    }

    if (WvQueryPersistedMode(&SavedWidth, &SavedHeight))
    {
        BOOLEAN Found = FALSE;

        for (Index = 0; Index < g_WvMonitorModeCount; Index++)
        {
            if (g_WvMonitorModes[Index].VideoSignalInfo.ActiveSize.cx == SavedWidth &&
                g_WvMonitorModes[Index].VideoSignalInfo.ActiveSize.cy == SavedHeight)
            {
                Best = Index;
                Found = TRUE;
                break;
            }
        }
        DPRINT1("DxgKrnl: wvidpn: modo persistido %lux%lu %s\n",
                SavedWidth, SavedHeight,
                Found ? "validado para el arranque" : "no soportado; se usa el recomendado");
    }

    *Width = g_WvMonitorModes[Best].VideoSignalInfo.ActiveSize.cx;
    *Height = g_WvMonitorModes[Best].VideoSignalInfo.ActiveSize.cy;
    if (g_WvMonitorModes[Best].VideoSignalInfo.VSyncFreq.Denominator)
    {
        g_WvShadowFrequency =
            (g_WvMonitorModes[Best].VideoSignalInfo.VSyncFreq.Numerator +
             g_WvMonitorModes[Best].VideoSignalInfo.VSyncFreq.Denominator / 2) /
            g_WvMonitorModes[Best].VideoSignalInfo.VSyncFreq.Denominator;
    }
    if (!*Width || !*Height)
        return STATUS_DEVICE_DATA_ERROR;

    DPRINT1("DxgKrnl: wvidpn: modo inicial %lux%lu elegido entre %lu modos (indice %lu)\n",
            *Width, *Height, g_WvMonitorModeCount, Best);
    return STATUS_SUCCESS;
}

/*
 * DxgkIntWvModeset: monta el VidPn de un camino y se lo pide al miniport.
 */
NTSTATUS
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
    DXGKRNL_LOCKSTATE LockState;
    ULONG OldPrimarySize = g_WvPrimarySize;
    PVOID OldPrivateData = g_WvPrimaryPrivateData;
    ULONG OldPrivateSize = g_WvPrimaryPrivateSize;

    if (!WvInMiniport(g_MiniportInitData.DxgkDdiIsSupportedVidPn) ||
        !WvInMiniport(EnumCofunc) || !WvInMiniport(Commit))
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport no tiene los DDI de VidPn\n");
        return STATUS_NOT_SUPPORTED;
    }

    if (!g_WvMonitorModeCount)
        return STATUS_DEVICE_NOT_READY;

    /* El VidPn: fuente 0 -> la salida con monitor, sin transformar */
    RtlZeroMemory(VidPn, sizeof(*VidPn));
    VidPn->Source = WvNewSourceSet();
    VidPn->Target = WvNewTargetSet();
    if (!VidPn->Source || !VidPn->Target)
        return STATUS_NO_MEMORY;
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
    SourceMode->Format.Graphics.Stride = DxgWddmQueryShadowPitch(Width, Height);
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

    if (!NT_SUCCESS(Status))
        return Status;
    if (!VidPn->HasPath || !VidPn->Source || !VidPn->Target)
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport dejo el VidPn sin camino o sin conjuntos\n");
        return STATUS_DEVICE_DATA_ERROR;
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
            return STATUS_NOT_SUPPORTED;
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
        return STATUS_NOT_SUPPORTED;
    }

    /*
     * 5. La superficie primaria. La crea el miniport (CreateAllocation con
     * los datos privados de GetStandardAllocationDriverData).
     */
    RtlZeroMemory(&Allocation, sizeof(Allocation));
    {
        DXGKRNL_LOCKSTATE LockState;
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        DxgkIntProbeCreatePrimarySurface(Context, Width, Height, &Allocation);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    }
    if (!Allocation.hAllocation)
    {
        DPRINT1("DxgKrnl: wvidpn: no hay superficie primaria: no se hace commit\n");
        return STATUS_NO_MEMORY;
    }
    g_WvPrimarySize = (ULONG)Allocation.Size;
    g_WvPrimaryPrivateData = Allocation.pPrivateDriverData;
    g_WvPrimaryPrivateSize = Allocation.PrivateDriverDataSize;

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
    {
        DXGKRNL_LOCKSTATE LockState;
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = Commit(Context, &CommitArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    }
    DPRINT1("DxgKrnl: wvidpn: CommitVidPn -> 0x%lx\n", (ULONG)Status);
    if (!NT_SUCCESS(Status))
        goto FailPrimary;

    /* El commit puede dejar el codec activo. Mantener la fuente oculta hasta
     * que la primaria asociada tenga todo su contenido inicializado. */
    if (WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility))
    {
        WV_DDI SetVisibility = (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility;
        WV_ARG_SETVIDPNSOURCEVISIBILITY VisibilityArg;
        DXGKRNL_LOCKSTATE LockState;

        VisibilityArg.VidPnSourceId = 0;
        VisibilityArg.Visible = FALSE;
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = SetVisibility(Context, &VisibilityArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        DPRINT1("DxgKrnl: wvidpn: fuente oculta para inicializar primaria -> 0x%lx\n",
                (ULONG)Status);
        if (!NT_SUCCESS(Status))
            goto FailPrimary;
    }
    else
    {
        Status = STATUS_NOT_SUPPORTED;
        goto FailPrimary;
    }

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
        DXGKRNL_LOCKSTATE LockState;

        RtlZeroMemory(&SourceArg, sizeof(SourceArg));
        SourceArg.VidPnSourceId = 0;
        SourceArg.PrimarySegment = WV_PRIMARY_SEGMENT;
        SourceArg.PrimaryAddress = WV_PRIMARY_ADDRESS;
        SourceArg.hAllocation = Allocation.hAllocation;
        SourceArg.ContextCount = 0;
        SourceArg.Flags = WV_SETVIDPNSOURCEADDRESS_MODECHANGE;

        DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress(0, segmento %lu, direccion 0, primaria %p)...\n",
                (ULONG)WV_PRIMARY_SEGMENT, Allocation.hAllocation);
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = SetSourceAddress(Context, &SourceArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress -> 0x%lx\n", (ULONG)Status);
        if (!NT_SUCCESS(Status))
            goto FailPrimary;
    }
    else
    {
        Status = STATUS_NOT_SUPPORTED;
        goto FailPrimary;
    }

    /* Inicializar toda la primaria antes de hacerla visible. WvFillPrimary
     * habilita la fuente solo despues de completar el Fill y preparar Present. */
    Status = WvFillPrimary(Context, Allocation.hAllocation, Width, Height, 0);
    if (!NT_SUCCESS(Status))
    {
        if (g_WvShadowGpuReady || g_WvPresentContext)
            (VOID)DxgkIntWvDestroyPresentation();
        if (g_WvPrimaryForExp == Allocation.hAllocation)
            g_WvPrimaryForExp = NULL;
        goto FailPrimary;
    }
    return STATUS_SUCCESS;

FailPrimary:
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    if (g_MiniportDeviceContext && WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility))
    {
        WV_ARG_SETVIDPNSOURCEVISIBILITY VisArg;
        VisArg.VidPnSourceId = 0;
        VisArg.Visible = FALSE;
        ((WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility)(g_MiniportDeviceContext, &VisArg);
    }
    DxgWddmReleasePrimaryReferences(NULL);
    DxgkIntProbeDestroyPrimarySurface(Context, Allocation.hAllocation,
                                      Allocation.pPrivateDriverData);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    g_WvPrimarySize = OldPrimarySize;
    g_WvPrimaryPrivateData = OldPrivateData;
    g_WvPrimaryPrivateSize = OldPrivateSize;
    return Status;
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
#define WV_OP_UNMAP_APERTURE_SEGMENT 6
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

#if defined(_AMD64_)
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Fill.Destination.SegmentAddress) == 0x48);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, MapApertureSegment.MdlOffset) == 0x5C);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, hSystemContext) == 0x128);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, SubmissionFenceId) == 0x3C);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, Flags) == 0x48);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, NodeOrdinal) == 0x58);
C_ASSERT(sizeof(WV_ARG_SUBMITCOMMAND) == 0x60);
#else
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Fill.Destination.SegmentAddress) == 0x30);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, MapApertureSegment.MdlOffset) == 0x34);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, hSystemContext) == 0x118);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, SubmissionFenceId) == 0x2C);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, Flags) == 0x38);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, NodeOrdinal) == 0x48);
C_ASSERT(sizeof(WV_ARG_SUBMITCOMMAND) == 0x50);
#endif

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

/* Manda a la GPU lo que el miniport escribio en [Start, End) del buffer */
static ULONGLONG g_WvActiveScanBase = WV_PRIMARY_ADDRESS;
static BOOLEAN g_WvBootDone = FALSE;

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
    NTSTATUS Status;
    KIRQL OldIrql;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.hContext = g_WvPaging.hContext;
    Arg.DmaBufferSegmentId = g_WvPaging.SubmitSegment;
    Arg.DmaBufferPhysicalAddress = g_WvPaging.SubmitAddress;
    Arg.DmaBufferSize = WV_PAGING_BUFFER_SIZE;
    Arg.DmaBufferSubmissionStartOffset = Start;
    Arg.DmaBufferSubmissionEndOffset = End;
    Arg.pDmaBufferPrivateData = g_WvPaging.Private;
    Arg.DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
    Arg.DmaBufferPrivateDataSubmissionStartOffset = 0;
    Arg.DmaBufferPrivateDataSubmissionEndOffset = PrivateEnd;
    DxgWddmLockSubmission();
    Arg.SubmissionFenceId = DxgWddmNextSubmissionFence(g_WvPaging.Node);
    Arg.Flags = 1;
    Arg.NodeOrdinal = g_WvPaging.Node;
    Arg.EngineOrdinal = 0;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    Status = Submit(Context, &Arg);
    KeLowerIrql(OldIrql);
    if (!NT_SUCCESS(Status))
        DxgWddmRollbackSubmissionFence(g_WvPaging.Node, Arg.SubmissionFenceId);
    DxgWddmUnlockSubmission();

    if (NT_SUCCESS(Status))
    {
        Status = DxgkIntWaitForFence(g_WvPaging.Node,
                                     Arg.SubmissionFenceId,
                                     2000);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: wvidpn: fence paging %s (%lu) no completo: 0x%lx\n",
                    What, Arg.SubmissionFenceId, (ULONG)Status);
        }
    }
    return Status;
}


static BOOLEAN g_WvGpuReachable;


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
        if (g_WvBootDone || (ULONGLONG)Arg->MultipassOffset * PAGE_SIZE >= WV_PAGING_BUFFER_SIZE)
        {
            Arg->pDmaBuffer = g_WvPaging.Buffer;
            Arg->DmaSize = WV_PAGING_BUFFER_SIZE;
        }
        else
        {
            Arg->pDmaBuffer = (PUCHAR)g_WvPaging.Buffer + (ULONG)Arg->MultipassOffset * PAGE_SIZE;
            Arg->DmaSize = WV_PAGING_BUFFER_SIZE - (ULONG)Arg->MultipassOffset * PAGE_SIZE;
        }
        Arg->pDmaBufferPrivateData = g_WvPaging.Private;
        Arg->DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
        Arg->hSystemContext = g_WvPaging.hContext;

        Status = Build(Context, Arg);
        Used = (ULONG)((PUCHAR)Arg->pDmaBuffer - g_WvPaging.Buffer);
        PrivateUsed = (ULONG)((PUCHAR)Arg->pDmaBufferPrivateData - g_WvPaging.Private);

        if (!g_WvBootDone)
        {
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
        }
        else if (Status != STATUS_SUCCESS && Status != WV_STATUS_INSUFFICIENT_DMA)
        {
            DPRINT1("DxgKrnl: wvidpn: BuildPagingBuffer %s pasada %lu FALLO 0x%lx\n",
                    What, Pass, (ULONG)Status);
        }

        if (Status != STATUS_SUCCESS && Status != WV_STATUS_INSUFFICIENT_DMA)
            return Status;

        if (Used && Used <= WV_PAGING_BUFFER_SIZE)
        {
            if (!g_WvBootDone)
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
            }

            {
                static volatile LONG RuntimeLogCount = 0;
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

                        /*
                         * nvlddmkm puede anteponer comandos de 8 bytes (p.ej.
                         * 2001800b 70000000) antes de las PTE inline, dejando
                         * W[Index + 11] a 0. Las PTE inline siempre acaban
                         * justo antes del LAUNCH_DMA en Index * 4.
                         */
                        if (Source == 0 && Index * 4 > Bytes)
                            Source = Index * 4 - Bytes;

                        if (!g_WvBootDone)
                        {
                            DPRINT1("DxgKrnl: wvidpn:   copia de tabla en +0x%lx: %lu bytes desde la VA 0x%08lx:%08lx (buffer +0x%lx) a la fisica 0x%llx\n",
                                    Index * 4, Bytes, W[Index + 13], W[Index + 11], Source, Table);
                        }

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
                                if (!g_WvBootDone)
                                    DxgkIntProbeVramDump("tabla escrita", Table, 4);
                                if (!g_WvBootDone && Bytes <= sizeof(g_WvSavedPte))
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
                                    if (!g_WvBootDone)
                                    {
                                        DPRINT1("DxgKrnl: wvidpn:   tabla en memoria del sistema 0x%llx (modo %lu), antes: %08lx %08lx %08lx %08lx\n",
                                                Table, W[Index + 2], Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                    }
                                    RtlCopyMemory(Mapped, g_WvPaging.Buffer + Source, Bytes);
                                    if (!g_WvBootDone)
                                    {
                                        DPRINT1("DxgKrnl: wvidpn:   tabla en memoria del sistema, escrita: %08lx %08lx %08lx %08lx\n",
                                                Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                    }
                                    else if (InterlockedIncrement(&RuntimeLogCount) <= 12)
                                    {
                                        DPRINT1("DxgKrnl: wvidpn: %s PTEs +%lx -> sys 0x%llx (%lu B): %08lx %08lx %08lx %08lx\n",
                                                What, Source, Table, Bytes,
                                                Mapped[0], Mapped[1],
                                                Bytes >= 12 ? Mapped[2] : 0,
                                                Bytes >= 16 ? Mapped[3] : 0);
                                    }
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
                else if (!g_WvBootDone)
                    DPRINT1("DxgKrnl: wvidpn:   nada que mandar a la GPU tras las copias\n");
            }
        }

        if (Status == STATUS_SUCCESS)
            return STATUS_SUCCESS;
    }

    return WV_STATUS_INSUFFICIENT_DMA;
}


static
NTSTATUS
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
    NTSTATUS LastFailStatus = STATUS_SUCCESS;

    if (!WvInMiniport(CreateDevice) || !WvInMiniport(CreateContext) ||
        !WvInMiniport(g_MiniportInitData.DxgkDdiBuildPagingBuffer) ||
        !WvInMiniport(g_MiniportInitData.DxgkDdiSubmitCommand))
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport no tiene los DDI de paginacion\n");
        return STATUS_NOT_SUPPORTED;
    }

    g_WvShadowGpuBlocked = FALSE;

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
            return Status;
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
            return STATUS_UNSUCCESSFUL;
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
                g_WvPresentDmaSize = PArg.DmaBufferSize;
                g_WvPresentPrivateSize = PArg.DmaBufferPrivateDataSize;
                g_WvPresentAllocationListSize = PArg.AllocationListSize;
                g_WvPresentPatchListSize = PArg.PatchLocationListSize;
                g_WvNodeCtx[7] = PArg.hContext;     /* ranura 7 = contexto KERNEL (Flags 0, sin datos privados) */
                break;
            }
        }
    }

    /*
     * 2. Preparacion de la GPU.
     *
     * El buffer de paginacion va en la apertura (segmento 1, direccion 0).
     * BuildPagingBuffer construye el mapeo y el Fill de residency de la
     * primaria. La copia de tablas que el miniport deja en el buffer sigue
     * siendo necesaria para que el canal alcance la primaria en 0x300000.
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
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("DxgKrnl: wvidpn: mapeo del buffer de paginacion fallo 0x%lx\n",
                        (ULONG)Status);
            }
        }
    }

    /* Fill de residency de la primaria: debe ejecutarse en CADA modeset
     * (no solo al arrancar), porque WvDestroyPrimary limpia g_WvPrimaryForExp
     * y cada resolucion crea una nueva allocation primaria. */
    if (g_WvPaging.Mdl && hPrimary && g_WvPrimaryForExp != hPrimary)
    {
        ULONG FillSize = (g_WvPrimarySize && g_WvPrimarySize <= 0x2000000)
                             ? g_WvPrimarySize
                             : WV_PROBE_VRAM_SIZE;

        RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.Operation = WV_OP_FILL;
        Arg.Fill.hAllocation = hPrimary;
        Arg.Fill.FillSize = FillSize;
        Arg.Fill.FillPattern = Color;
        Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
        Arg.Fill.Destination.SegmentAddress = WV_PRIMARY_ADDRESS;

        Status = WvBuildAndSubmit(Context, &Arg, "residency de la primaria");
        g_WvPrimaryForExp = hPrimary;
        g_WvGpuReachable = NT_SUCCESS(Status);
        if (!g_WvGpuReachable)
        {
            LastFailStatus = Status;
            DPRINT1("DxgKrnl: wvidpn: residency de la primaria fallo 0x%lx (size=0x%lx); scanout en 0x0\n",
                    (ULONG)Status, FillSize);
            if (Width != 1024)
            {
                g_WvShadowGpuBlocked = TRUE;
                return Status;
            }
        }
    }

    /* La sombra conserva su direccion lineal para win32k. El miniport la registra
     * como SHADOWSURFACE y recibe las mismas paginas para hacer el Blit. */
    if (g_WvShadow && g_WvPresentContext && !g_WvShadowGpuReady)
    {
        Status = DxgWddmInitializePresentContext(&g_WvPresent,
                                                 g_WvPaging.hDevice,
                                                 g_WvPresentContext,
                                                 g_WvPresentNode,
                                                 g_WvPresentDmaSize,
                                                 g_WvPresentPrivateSize,
                                                 g_WvPresentAllocationListSize,
                                                 g_WvPresentPatchListSize);
        if (NT_SUCCESS(Status))
        {
            Status = DxgWddmCreateShadowSurface(&g_WvPresent,
                                                g_WvShadow,
                                                Width,
                                                Height,
                                                g_WvShadowPitch,
                                                &g_WvShadowAllocation);
            g_WvShadowGpuReady = NT_SUCCESS(Status);
            if (!g_WvShadowGpuReady)
                LastFailStatus = Status;
        }
        else
        {
            LastFailStatus = Status;
            DPRINT1("DxgKrnl: wvidpn: contexto Present sistema fallo 0x%lx; PRAMIN queda como fallback\n",
                    (ULONG)Status);
        }

        if (!g_WvShadowGpuReady && Width != 1024)
        {
            /* El swizzle PRAMIN solo se calibro para 1024 de ancho. */
            g_WvShadowGpuBlocked = TRUE;
        }
    }
    else if (!g_WvPresentContext && Width != 1024)
    {
        LastFailStatus = STATUS_DEVICE_NOT_READY;
        g_WvShadowGpuBlocked = TRUE;
    }

    if (!g_WvShadow || !g_WvFront || !g_WvPaging.hContext)
        return STATUS_INSUFFICIENT_RESOURCES;

    if (!g_WvShadowGpuReady && g_WvShadowGpuBlocked)
        return NT_SUCCESS(LastFailStatus) ? STATUS_UNSUCCESSFUL : LastFailStatus;

    /* La primaria y el scanout comparten una unica direccion dentro del
     * segmento. El Fill anterior ya dejo esa allocation completamente
     * inicializada; solo ahora se permite al codec explorarla. */
    {
        ULONG Tick = 0;
        ULONG Total = 0;
        ULONGLONG ScanBase = WV_PRIMARY_ADDRESS;
        WV_DDI SetVisibility = (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility;
        WV_ARG_SETVIDPNSOURCEVISIBILITY VisibilityArg;
        DXGKRNL_LOCKSTATE LockState;

        if (!WvInMiniport(SetVisibility))
            return STATUS_NOT_SUPPORTED;

        g_WvActiveScanBase = ScanBase;
        RtlZeroMemory(&VisibilityArg, sizeof(VisibilityArg));
        VisibilityArg.VidPnSourceId = 0;
        VisibilityArg.Visible = TRUE;
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = SetVisibility(Context, &VisibilityArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        DPRINT1("DxgKrnl: wvidpn: fuente visible con primaria inicializada -> 0x%lx\n",
                (ULONG)Status);
        if (!NT_SUCCESS(Status))
            return Status;

        g_WvBootDone = TRUE;
        InterlockedExchange(&g_WvModesetInProgress, 0);

        if (g_WvShadowGpuReady)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION: sombra NVIDIA %p (%lux%lu) -> primary por DxgkDdiPresent; PRAMIN solo como fallback, scanout 0x%llx\n",
                    g_WvShadow, Width, Height, ScanBase);
        }
        else
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION: la sombra %p (%lux%lu) se copia a la VRAM por PRAMIN (via C), scanout en 0x%llx%s\n",
                    g_WvShadow, Width, Height, ScanBase,
                    ScanBase ? " (la GPU presenta desde ahi)" : " (respaldo: primaria 0x0)");
        }

        g_WvShadowGeneration++;
        DPRINT1("DxgKrnl: wvidpn: sombra generacion %lu lista (%lux%lu)\n",
                g_WvShadowGeneration, Width, Height);
        KeSetEvent(&g_WvShadowChangeEvent, IO_NO_INCREMENT, FALSE);

        while (!g_WvModesetPending && !g_WvModesetStop)
        {
            LARGE_INTEGER Pause;
            ULONG Written;
            ULONG PitchBytes = g_WvShadowPitch ? g_WvShadowPitch : (Width * sizeof(ULONG));
            ULONG StridePixels = PitchBytes / sizeof(ULONG);

            /* El refresco periodico solo pertenece al fallback. Con la salida
             * GPU activa no hay ningun acceso PRAMIN, ni siquiera centinelas. */
            if (!g_WvShadowGpuReady && !g_WvShadowGpuBlocked &&
                (Tick == 8 || (Tick % 512) == 511))
            {
                RtlFillMemory(g_WvFront, (SIZE_T)PitchBytes * Height, 0xA5);
            }

            if (g_WvShadowGpuReady && DxgIntCompositorIsRegistered())
            {
                /* Con DWM activo la escena compuesta es la unica fuente de
                 * scanout. Presentar aqui tambien la sombra GDI alterna dos
                 * imagenes distintas y produce parpadeo. Al desactivar DWM,
                 * el siguiente ProbeShadowChanged restaura este fallback. */
                Written = 0;
            }
            else if (g_WvShadowGpuReady)
            {
                Written = DxgkIntProbeShadowChanged(g_WvShadow, g_WvFront,
                                                    Width, Height, StridePixels);
                if (Written)
                {
                    WvLockScene();
                    /* Repetir la decision con el mutex adquirido: ON/OFF
                     * pudo cambiar mientras este hilo esperaba. */
                    if (DxgIntCompositorIsRegistered())
                    {
                        Written = 0;
                        Status = STATUS_SUCCESS;
                    }
                    else
                    {
                        Status = DxgWddmPresentShadow(&g_WvPresent,
                                                      &g_WvShadowAllocation,
                                                      Width,
                                                      Height);
                    }
                    KeReleaseMutex(&g_WvSceneMutex, FALSE);
                    if (!NT_SUCCESS(Status))
                    {
                        DPRINT1("DxgKrnl: wvidpn: Present SHADOW fallo 0x%lx; GPU en estado desconocido, PRAMIN inhibido\n",
                                (ULONG)Status);
                        g_WvShadowGpuReady = FALSE;
                        g_WvShadowGpuBlocked = TRUE;
                        Written = 0;
                    }
                }
            }
            else if (!g_WvShadowGpuBlocked)
            {
                Written = DxgkIntProbeVramBlit(ScanBase, g_WvShadow, g_WvFront,
                                               Width, Height, StridePixels);
            }
            else
            {
                Written = 0;
            }
            Total += Written;

            if (Tick < 4 || (Tick % 512) == 0)
            {
                DPRINT1("DxgKrnl: wvidpn: presentacion: pasada %lu, %lu bloques ahora, %lu en total, modo %s, win32k %s\n",
                        Tick, Written, Total,
                        g_WvShadowGpuReady ? "GPU" : (g_WvShadowGpuBlocked ? "BLOQUEADO" : "PRAMIN"),
                        g_WvShadowTaken ? "dibuja en la sombra" : "no ha pedido la sombra");
                if (!g_WvShadowGpuReady && !g_WvShadowGpuBlocked)
                {
                    ULONG OffFirst =
                        DxgkIntProbeExpectedOffset((ULONG)ScanBase, 0, 0, Width, Height);
                    ULONG OffLast =
                        DxgkIntProbeExpectedOffset((ULONG)ScanBase, Width - 1, Height - 1, Width, Height);
                    ULONG VFirst = DxgkIntProbeVramRead1(ScanBase + OffFirst);
                    ULONG VLast = DxgkIntProbeVramRead1(ScanBase + OffLast);
                    ULONG SFirst = g_WvShadow[0];
                    ULONG SLast = g_WvShadow[(SIZE_T)(Height - 1) * StridePixels + (Width - 1)];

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

    return STATUS_SUCCESS;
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
static KMUTEX g_WvModesetMutex;
static volatile LONG g_WvModesetMutexState;
static volatile LONG g_WvModesetHotplug;
static volatile LONG g_WvModesetThreadStarted;
#define WV_RETIRED_SHADOW_SLOTS 4
static PULONG g_WvRetiredShadows[WV_RETIRED_SHADOW_SLOTS];

static
VOID
WvEnsureModesetInitialized(VOID)
{
    if (InterlockedCompareExchange(&g_WvModesetMutexState, 1, 0) == 0)
    {
        KeInitializeEvent(&g_WvModesetEvent, NotificationEvent, FALSE);
        KeInitializeEvent(&g_WvShadowChangeEvent, NotificationEvent, FALSE);
        KeInitializeMutex(&g_WvModesetMutex, 0);
        InterlockedExchange(&g_WvModesetMutexState, 2);
    }
    while (InterlockedCompareExchange(&g_WvModesetMutexState, 0, 0) != 2)
        YieldProcessor();
}

static
BOOLEAN
WvAllocateShadow(
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    ULONG Pitch = DxgWddmQueryShadowPitch(Width, Height);
    ULONG StridePixels = Pitch / sizeof(ULONG);
    ULONG TotalPixels = StridePixels * Height;
    SIZE_T BackingBytes = ((SIZE_T)Pitch * Height + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
    PULONG Shadow, Front;
    ULONG Index;

    if (g_WvShadow)
        return g_WvShadowWidth == Width && g_WvShadowHeight == Height;

    Shadow = ExAllocatePoolWithTag(NonPagedPool, BackingBytes, WV_TAG);
    Front = ExAllocatePoolWithTag(NonPagedPool, BackingBytes, WV_TAG);
    if (!Shadow || !Front)
    {
        if (Shadow) ExFreePoolWithTag(Shadow, WV_TAG);
        if (Front) ExFreePoolWithTag(Front, WV_TAG);
        return FALSE;
    }

    for (Index = 0; Index < TotalPixels; Index++)
    {
        Shadow[Index] = 0;
        Front[Index] = 0xFFFFFFFF;
    }

    g_WvShadowWidth = Width;
    g_WvShadowHeight = Height;
    g_WvShadowPitch = Pitch;
    g_WvFront = Front;
    g_WvShadow = Shadow;
    g_WvShadowGpuBlocked = FALSE;
    DPRINT1("DxgKrnl: wvidpn: sombra reservada %lux%lu pitch=%lu (%lu bytes)\n",
            Width, Height, Pitch, (ULONG)BackingBytes);
    return TRUE;
}

static
VOID
WvRetireCurrentShadow(VOID)
{
    ULONG Index;

    if (g_WvShadow)
    {
        for (Index = 0; Index < WV_RETIRED_SHADOW_SLOTS; Index++)
        {
            if (!g_WvRetiredShadows[Index])
                break;
        }
        if (Index < WV_RETIRED_SHADOW_SLOTS)
        {
            g_WvRetiredShadows[Index] = g_WvShadow;
        }
        else
        {
            DPRINT1("DxgKrnl: wvidpn: demasiadas sombras retiradas; se conserva la actual\n");
            return;
        }
        g_WvShadow = NULL;
    }
    if (g_WvFront)
    {
        ExFreePoolWithTag(g_WvFront, WV_TAG);
        g_WvFront = NULL;
    }
    g_WvShadowWidth = 0;
    g_WvShadowHeight = 0;
    g_WvShadowPitch = 0;
}

static
NTSTATUS
WvDrainPrimaryContexts(VOID)
{
    ULONG Index;

    for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
    {
        ULONG Fence = 0, Node = 0;
        KIRQL OldIrql;
        NTSTATUS Status;

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);
        if (DxgContexts[Index].InUse && DxgContexts[Index].LastSubmittedFence)
        {
            Fence = DxgContexts[Index].LastSubmittedFence;
            Node = DxgContexts[Index].NodeOrdinal;
        }
        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

        if (!Fence)
            continue;
        Status = DxgkIntWaitForFence(Node, Fence, 2000);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: wvidpn: primaria conservada por fence %lu pendiente: 0x%lx\n",
                    Fence, (ULONG)Status);
            return Status;
        }
    }
    return STATUS_SUCCESS;
}

static
NTSTATUS
WvDestroyPrimary(VOID)
{
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!g_WvPrimaryForExp)
        return STATUS_SUCCESS;

    /* Adquirir MiniportLock ANTES de drenar fences para impedir que un Present
     * o Render concurrente envie un nuevo Submit tras el fence drenado.
     * DxgkIntWaitForFence espera el evento de DPC y no readquiere este lock. */
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    if (!g_WvPrimaryForExp)
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return STATUS_SUCCESS;
    }

    Status = WvDrainPrimaryContexts();
    if (!NT_SUCCESS(Status))
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return Status;
    }

    if (g_MiniportDeviceContext && WvInMiniport(g_MiniportInitData.DxgkDdiSetPointerPosition))
    {
        WV_ARG_SETPOINTERPOSITION PosArg;
        RtlZeroMemory(&PosArg, sizeof(PosArg));
        PosArg.VidPnSourceId = 0;
        PosArg.Flags = 0;
        ((WV_DDI)g_MiniportInitData.DxgkDdiSetPointerPosition)(g_MiniportDeviceContext, &PosArg);
    }
    if (g_MiniportDeviceContext && WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility))
    {
        WV_ARG_SETVIDPNSOURCEVISIBILITY VisArg;
        VisArg.VidPnSourceId = 0;
        VisArg.Visible = FALSE;
        ((WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility)(g_MiniportDeviceContext, &VisArg);
    }

    DxgWddmReleasePrimaryReferences(NULL);
    DxgkIntProbeDestroyPrimarySurface(g_WvRequest.Context,
                                      g_WvPrimaryForExp,
                                      g_WvPrimaryPrivateData);

    g_WvPrimaryForExp = NULL;
    g_WvPrimarySize = 0;
    g_WvPrimaryPrivateData = NULL;
    g_WvPrimaryPrivateSize = 0;
    g_WvActiveScanBase = WV_PRIMARY_ADDRESS;
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    return STATUS_SUCCESS;
}

static
VOID
NTAPI
WvModesetThread(
    _In_ PVOID Parameter)
{
    ULONG LastGoodTargetId = 0;
    ULONG LastGoodWidth = 0;
    ULONG LastGoodHeight = 0;
    ULONG LastGoodFrequency = 60;

    UNREFERENCED_PARAMETER(Parameter);

    /* Inicializar los buffers diferidos del cursor a PASSIVE_LEVEL antes de
     * que cualquier llamada a IRQL elevada pueda invocarlos. */
    WvEnsurePointerWorkInitialized();

    /* StartDevice ya ha terminado antes de programar este trabajo. No hay
     * ninguna espera temporal: cada DDI y cada envio se sincroniza por su
     * estado o por su fence. */

    for (;;)
    {
        WV_MODESET_REQUEST Request;
        NTSTATUS TeardownStatus;
        ULONG RequestedFrequency;

        KeWaitForSingleObject(&g_WvModesetEvent, Executive, KernelMode, FALSE, NULL);
        if (g_WvModesetStop)
            break;
        if (!g_WvModesetPending)
            continue;

        KeWaitForSingleObject(&g_WvModesetMutex, Executive, KernelMode, FALSE, NULL);
        g_WvModesetPending = 0;
        KeClearEvent(&g_WvModesetEvent);
        Request = g_WvRequest;
        RequestedFrequency = g_WvShadowFrequency ? g_WvShadowFrequency : 60;
        KeReleaseMutex(&g_WvModesetMutex, FALSE);

        if (g_WvModesetHotplug)
        {
            g_WvModesetHotplug = 0;
            g_DxgkConnectedTarget = 0;
            DxgkIntSystemDisplayExperiment(g_WvRequest.Context, g_DxgkChildCount);
            Request.TargetId = g_DxgkConnectedTarget;
            if (Request.TargetId)
            {
                if (!NT_SUCCESS(DxgkIntWvChooseInitialMode(g_WvRequest.Context,
                                                           Request.TargetId,
                                                           &Request.Width,
                                                           &Request.Height)))
                {
                    Request.TargetId = 0;
                }
            }
        }

        if (Request.TargetId)
        {
            NTSTATUS ModesetStatus;

            if (!WvAllocateShadow(Request.Width, Request.Height))
            {
                DPRINT1("DxgKrnl: wvidpn: no se pudo reservar la sombra %lux%lu\n",
                        Request.Width, Request.Height);
                ModesetStatus = STATUS_INSUFFICIENT_RESOURCES;
            }
            else
            {
                ModesetStatus = DxgkIntWvModeset(Request.Context, Request.TargetId,
                                                 Request.Width, Request.Height);
            }

            if (NT_SUCCESS(ModesetStatus))
            {
                LastGoodTargetId = Request.TargetId;
                LastGoodWidth = Request.Width;
                LastGoodHeight = Request.Height;
                LastGoodFrequency = RequestedFrequency;
            }
            else
            {
                NTSTATUS RestoreStatus = ModesetStatus;

                WvRetireCurrentShadow();
                g_WvShadowGpuBlocked = FALSE;

                if (LastGoodTargetId && LastGoodWidth && LastGoodHeight)
                {
                    DPRINT1("DxgKrnl: wvidpn: modo nuevo %lux%lu fallo 0x%lx; restaurando %lux%lu@%luHz\n",
                            Request.Width, Request.Height, (ULONG)ModesetStatus,
                            LastGoodWidth, LastGoodHeight, LastGoodFrequency);
                    g_WvShadowFrequency = LastGoodFrequency;
                    if (WvAllocateShadow(LastGoodWidth, LastGoodHeight))
                    {
                        RestoreStatus = DxgkIntWvModeset(Request.Context,
                                                         LastGoodTargetId,
                                                         LastGoodWidth,
                                                         LastGoodHeight);
                    }
                    else
                    {
                        RestoreStatus = STATUS_INSUFFICIENT_RESOURCES;
                    }
                }

                if (!NT_SUCCESS(RestoreStatus))
                {
                    WvRetireCurrentShadow();
                    g_WvModesetFailStatus = ModesetStatus;
                    InterlockedExchange(&g_WvModesetInProgress, 0);
                    KeSetEvent(&g_WvShadowChangeEvent, IO_NO_INCREMENT, FALSE);
                    continue;
                }
            }
        }

        /* El loop de Present termina al llegar otra solicitud. Bloquear cursor
         * y DDIs de display mientras se drenan y destruyen los objetos del modo
         * anterior y hasta que el nuevo modo quede activo. */
        InterlockedExchange(&g_WvModesetInProgress, 1);
        TeardownStatus = DxgkIntWvDestroyPresentation();
        if (!NT_SUCCESS(TeardownStatus))
            continue;
        TeardownStatus = WvDestroyPrimary();
        if (!NT_SUCCESS(TeardownStatus))
            continue;
        WvRetireCurrentShadow();
    }

    g_WvModesetThreadStarted = 0;
    PsTerminateSystemThread(STATUS_SUCCESS);
}

VOID
DxgkIntWvScheduleModeset(
    _In_ PVOID Context,
    _In_ ULONG TargetId,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    NTSTATUS Status = STATUS_SUCCESS;

    WvEnsureModesetInitialized();

    /* La escena experimental tiene dimensiones fijas. No destruir el modo
     * actual ni activar un fallback directo si el nuevo modo no coincide. */
    if (DxgIntCompositorIsRegistered() &&
        (Width != 1024 || Height != 768))
    {
        DPRINT1("DxgKrnl: wvidpn: modo %lux%lu rechazado con escena DWM fija 1024x768\n",
                Width, Height);
        return;
    }

    /* La primera creacion de PDEV puede ocurrir antes de que el worker
     * empiece el VidPn. La sombra inicial debe existir ya para CddQueryShadow;
     * los modos posteriores se crean al procesar cada solicitud. */
    if (!g_WvModesetThreadStarted && !WvAllocateShadow(Width, Height))
    {
        DPRINT1("DxgKrnl: wvidpn: no se pudo reservar la sombra inicial %lux%lu\n",
                Width, Height);
        return;
    }

    KeWaitForSingleObject(&g_WvModesetMutex, Executive, KernelMode, FALSE, NULL);
    g_WvRequest.Context = Context;
    g_WvRequest.TargetId = TargetId;
    g_WvRequest.Width = Width;
    g_WvRequest.Height = Height;
    g_WvModesetPending = 1;
    KeReleaseMutex(&g_WvModesetMutex, FALSE);

    if (!g_WvModesetThreadStarted)
    {
        HANDLE Thread;

        g_WvModesetThreadStarted = 1;
        Status = PsCreateSystemThread(&Thread, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                                      WvModesetThread, NULL);
        if (NT_SUCCESS(Status))
            ZwClose(Thread);
        else
            g_WvModesetThreadStarted = 0;
    }
    KeSetEvent(&g_WvModesetEvent, IO_NO_INCREMENT, FALSE);
    if (!NT_SUCCESS(Status))
        DPRINT1("DxgKrnl: wvidpn: no se pudo crear el worker de modos: 0x%lx\n",
                (ULONG)Status);
}

VOID
DxgkIntWvRequestHotplug(VOID)
{
    WvEnsureModesetInitialized();
    g_WvModesetHotplug = 1;
    g_WvModesetPending = 1;
    KeSetEvent(&g_WvModesetEvent, IO_NO_INCREMENT, FALSE);
}

static
VOID
WvLockScene(VOID)
{
    if (InterlockedCompareExchange(&g_WvSceneMutexState, 1, 0) == 0)
    {
        KeInitializeMutex(&g_WvSceneMutex, 0);
        InterlockedExchange(&g_WvSceneMutexState, 2);
    }
    while (InterlockedCompareExchange(&g_WvSceneMutexState, 0, 0) != 2)
        YieldProcessor();
    KeWaitForSingleObject(&g_WvSceneMutex, Executive, KernelMode, FALSE, NULL);
}

NTSTATUS
DxgkIntWvPresentComposedScene(
    _In_ const VOID *Pixels,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    DXGKRNL_SHADOW_PRIMARY Shadow;
    NTSTATUS Status;

    if (!Pixels || !Width || !Height)
        return STATUS_INVALID_PARAMETER;

    WvLockScene();
    /* ON/OFF se linealiza con el Present: una escena que esperaba el mutex
     * no puede aparecer despues de que el fallback haya sido reactivado. */
    if (!DxgIntCompositorIsRegistered())
    {
        Status = STATUS_NOT_FOUND;
        goto Cleanup;
    }
    Status = DxgkIntWvGetShadow(&Shadow);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    if (Shadow.Width != Width || Shadow.Height != Height ||
        Shadow.BitsPerPixel != 32 || !g_WvShadowGpuReady)
    {
        Status = STATUS_DEVICE_NOT_READY;
        goto Cleanup;
    }

    if (Shadow.Pitch == Width * sizeof(ULONG))
    {
        RtlCopyMemory(Shadow.Bits, Pixels, (SIZE_T)Width * Height * sizeof(ULONG));
    }
    else
    {
        const UCHAR *SrcRow = (const UCHAR *)Pixels;
        UCHAR *DstRow = (UCHAR *)Shadow.Bits;
        ULONG RowBytes = Width * sizeof(ULONG);
        ULONG Row;

        for (Row = 0; Row < Height; Row++)
        {
            RtlCopyMemory(DstRow, SrcRow, RowBytes);
            SrcRow += RowBytes;
            DstRow += Shadow.Pitch;
        }
    }
    KeMemoryBarrier();
    Status = DxgWddmPresentScene(&g_WvPresent, &g_WvShadowAllocation,
                                 Width, Height);

Cleanup:
    KeReleaseMutex(&g_WvSceneMutex, FALSE);
    return Status;
}

NTSTATUS
DxgkIntWvGetShadow(
    _Out_ struct _DXGKRNL_SHADOW_PRIMARY *Shadow)
{
    ULONG ResultLen = 0;

    if (!g_WvShadow)
        return STATUS_DEVICE_NOT_READY;

    RtlZeroMemory(Shadow, sizeof(*Shadow));
    Shadow->Size = sizeof(*Shadow);
    Shadow->Bits = g_WvShadow;
    Shadow->Width = g_WvShadowWidth;
    Shadow->Height = g_WvShadowHeight;
    Shadow->Pitch = g_WvShadowPitch ? g_WvShadowPitch : (g_WvShadowWidth * 4);
    Shadow->BitsPerPixel = 32;
    Shadow->Frequency = g_WvShadowFrequency;
    Shadow->Generation = g_WvShadowGeneration;
    Shadow->PhysicalDeviceObject = g_MiniportPdo;

    if (!NT_SUCCESS(DxgWddmReadDeviceRegString(L"DriverDesc",
                                               Shadow->DeviceDescription,
                                               sizeof(Shadow->DeviceDescription))) ||
        !Shadow->DeviceDescription[0])
    {
        if (!NT_SUCCESS(DxgWddmReadDeviceRegString(L"Device Description",
                                                   Shadow->DeviceDescription,
                                                   sizeof(Shadow->DeviceDescription))) ||
            !Shadow->DeviceDescription[0])
        {
            RtlZeroMemory(Shadow->DeviceDescription, sizeof(Shadow->DeviceDescription));
        }
    }

    if (!Shadow->DeviceDescription[0] && g_MiniportPdo)
    {
        if (!NT_SUCCESS(IoGetDeviceProperty(g_MiniportPdo,
                                            DevicePropertyDeviceDescription,
                                            sizeof(Shadow->DeviceDescription) - sizeof(WCHAR),
                                            Shadow->DeviceDescription,
                                            &ResultLen)) ||
            !Shadow->DeviceDescription[0])
        {
            RtlZeroMemory(Shadow->DeviceDescription, sizeof(Shadow->DeviceDescription));
        }
    }

    if (!Shadow->DeviceDescription[0] && g_DxgkrnlMiniportName[0])
    {
        _snwprintf(Shadow->DeviceDescription,
                   RTL_NUMBER_OF(Shadow->DeviceDescription) - 1,
                   L"%ls",
                   g_DxgkrnlMiniportName);
    }

    if (g_DxgkrnlMiniportName[0])
    {
        _snwprintf(Shadow->DeviceKey,
                   RTL_NUMBER_OF(Shadow->DeviceKey) - 1,
                   L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\%ls\\Device0",
                   g_DxgkrnlMiniportName);
    }

    g_WvShadowTaken = TRUE;

    {
        static volatile LONG ShadowLogCount;
        LONG LogCount = InterlockedIncrement(&ShadowLogCount);

        if (LogCount <= 8 || (LogCount & 1023) == 0)
        {
            DPRINT1("DxgKrnl: wvidpn: win32k recibe la sombra #%ld %p (%lux%lu) pdo=%p desc='%ls'\n",
                    LogCount, g_WvShadow, g_WvShadowWidth, g_WvShadowHeight,
                    Shadow->PhysicalDeviceObject, Shadow->DeviceDescription);
        }
    }
    return STATUS_SUCCESS;
}

NTSTATUS
DxgkIntWvWaitShadowChange(
    _Inout_ PULONG Generation)
{
    LARGE_INTEGER Timeout;

    if (!Generation)
        return STATUS_INVALID_PARAMETER;

    if (*Generation != g_WvShadowGeneration)
    {
        *Generation = g_WvShadowGeneration;
        return STATUS_SUCCESS;
    }

    KeClearEvent(&g_WvShadowChangeEvent);
    if (*Generation != g_WvShadowGeneration)
    {
        *Generation = g_WvShadowGeneration;
        return STATUS_SUCCESS;
    }

    Timeout.QuadPart = -10000LL * 1000;
    KeWaitForSingleObject(&g_WvShadowChangeEvent,
                          Executive,
                          KernelMode,
                          FALSE,
                          &Timeout);
    if (*Generation == g_WvShadowGeneration)
    {
        NTSTATUS FailStatus = g_WvModesetFailStatus;
        if (!NT_SUCCESS(FailStatus))
            return FailStatus;
        return STATUS_TIMEOUT;
    }

    *Generation = g_WvShadowGeneration;
    return STATUS_SUCCESS;
}

VOID
DxgkIntWvReleaseRetiredShadow(VOID)
{
    ULONG Index;

    for (Index = 0; Index < WV_RETIRED_SHADOW_SLOTS; Index++)
    {
        PULONG Retired = g_WvRetiredShadows[Index];
        g_WvRetiredShadows[Index] = NULL;
        if (Retired)
            ExFreePoolWithTag(Retired, WV_TAG);
    }
}

VOID
DxgkIntWvGetActiveMode(
    _Out_ PULONG Width,
    _Out_ PULONG Height)
{
    if (Width)
        *Width = g_WvShadowWidth ? g_WvShadowWidth : 1024;
    if (Height)
        *Height = g_WvShadowHeight ? g_WvShadowHeight : 768;
}

static
VOID
WvAddDisplayModeUnique(
    _Inout_ PDXGKRNL_DISPLAY_MODES Modes,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Frequency)
{
    ULONG i;

    if (!Width || !Height || Modes->Count >= DXGKRNL_MAX_DISPLAY_MODES)
        return;

    if (!Frequency)
        Frequency = 60;

    for (i = 0; i < Modes->Count; i++)
    {
        if (Modes->Modes[i].Width == Width &&
            Modes->Modes[i].Height == Height &&
            Modes->Modes[i].Frequency == Frequency)
        {
            return;
        }
    }

    Modes->Modes[Modes->Count].Width = Width;
    Modes->Modes[Modes->Count].Height = Height;
    Modes->Modes[Modes->Count].BitsPerPixel = 32;
    Modes->Modes[Modes->Count].Frequency = Frequency;
    Modes->Count++;
}

NTSTATUS
DxgkIntWvGetDisplayModes(
    _Out_ struct _DXGKRNL_DISPLAY_MODES *Modes)
{
    ULONG Count, i;

    if (!Modes)
        return STATUS_INVALID_PARAMETER;

    if (!g_WvShadow)
        return STATUS_DEVICE_NOT_READY;

    RtlZeroMemory(Modes, sizeof(*Modes));
    Modes->Size = sizeof(*Modes);

    Count = DxgkIntWvGetMonitorModeCount();
    for (i = 0; i < Count; i++)
    {
        ULONG W = 0, H = 0, Num = 0, Den = 0, Freq = 60;

        if (!DxgkIntWvGetMonitorMode(i, &W, &H, &Num, &Den))
            continue;
        if (Den)
            Freq = (Num + Den / 2) / Den;
        if (Freq < 50 || Freq > 240)
            Freq = 60;

        WvAddDisplayModeUnique(Modes, W, H, Freq);
    }

    /* Asegurar que el modo activo actual siempre forme parte de la lista. */
    if (g_WvShadowWidth && g_WvShadowHeight)
        WvAddDisplayModeUnique(Modes, g_WvShadowWidth, g_WvShadowHeight, g_WvShadowFrequency);

    return Modes->Count ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}

NTSTATUS
DxgkIntWvSetDisplayMode(
    _Inout_ struct _DXGKRNL_SET_DISPLAY_MODE *Request)
{
    ULONG Count, i, OldGen, Gen, MatchedFreq = 0;
    BOOLEAN Found = FALSE;

    if (!Request || Request->Size < sizeof(*Request) || !Request->Width || !Request->Height)
        return STATUS_INVALID_PARAMETER;

    if (!g_WvShadow || !g_WvModesetThreadStarted)
        return STATUS_DEVICE_NOT_READY;

    if (DxgIntCompositorIsRegistered() &&
        (Request->Width != 1024 || Request->Height != 768))
    {
        DPRINT1("DxgKrnl: wvidpn: cambio de modo %lux%lu rechazado con DWM fijo 1024x768\n",
                Request->Width, Request->Height);
        return STATUS_NOT_SUPPORTED;
    }

    if (g_WvShadowWidth == Request->Width && g_WvShadowHeight == Request->Height)
    {
        Request->Generation = g_WvShadowGeneration;
        return STATUS_SUCCESS;
    }

    Count = DxgkIntWvGetMonitorModeCount();
    for (i = 0; i < Count; i++)
    {
        ULONG W = 0, H = 0, Num = 0, Den = 0;

        if (DxgkIntWvGetMonitorMode(i, &W, &H, &Num, &Den) &&
            W == Request->Width && H == Request->Height)
        {
            Found = TRUE;
            if (Den)
                MatchedFreq = (Num + Den / 2) / Den;
            break;
        }
    }

    if (!Found)
    {
        DPRINT1("DxgKrnl: wvidpn: modo solicitado %lux%lu no figura en los %lu modos del monitor\n",
                Request->Width, Request->Height, Count);
        return STATUS_INVALID_PARAMETER;
    }

    WvEnsureModesetInitialized();

    KeWaitForSingleObject(&g_WvModesetMutex, Executive, KernelMode, FALSE, NULL);
    if (!g_WvRequest.Context || !g_WvRequest.TargetId)
    {
        KeReleaseMutex(&g_WvModesetMutex, FALSE);
        return STATUS_DEVICE_NOT_READY;
    }

    OldGen = g_WvShadowGeneration;
    g_WvModesetFailStatus = STATUS_SUCCESS;
    g_WvRequest.Width = Request->Width;
    g_WvRequest.Height = Request->Height;
    g_WvShadowFrequency = MatchedFreq ? MatchedFreq : (Request->Frequency ? Request->Frequency : 60);
    g_WvModesetHotplug = 0;
    g_WvModesetPending = 1;
    KeReleaseMutex(&g_WvModesetMutex, FALSE);

    DPRINT1("DxgKrnl: wvidpn: cambio de modo solicitado por usuario -> %lux%lu@%luHz (gen=%lu)\n",
            Request->Width, Request->Height, g_WvShadowFrequency, OldGen);
    KeSetEvent(&g_WvModesetEvent, IO_NO_INCREMENT, FALSE);

    Gen = OldGen;
    for (i = 0; i < 20; i++)
    {
        NTSTATUS WaitStatus = DxgkIntWvWaitShadowChange(&Gen);
        if (NT_SUCCESS(WaitStatus) && Gen != OldGen)
        {
            if (g_WvShadow && g_WvShadowWidth == Request->Width && g_WvShadowHeight == Request->Height)
            {
                Request->Generation = Gen;
                return STATUS_SUCCESS;
            }
            return STATUS_UNSUCCESSFUL;
        }
        if (WaitStatus != STATUS_TIMEOUT)
            return WaitStatus;
    }

    DPRINT1("DxgKrnl: wvidpn: timeout esperando cambio de modo %lux%lu\n",
            Request->Width, Request->Height);
    return STATUS_IO_TIMEOUT;
}

static
VOID
WvLockApplicationContexts(VOID)
{
    if (InterlockedCompareExchange(&g_WvApplicationMutexState, 1, 0) == 0)
    {
        KeInitializeMutex(&g_WvApplicationMutex, 0);
        InterlockedExchange(&g_WvApplicationMutexState, 2);
    }
    while (InterlockedCompareExchange(&g_WvApplicationMutexState, 0, 0) != 2)
        YieldProcessor();
    KeWaitForSingleObject(&g_WvApplicationMutex, Executive, KernelMode, FALSE, NULL);
}

static
VOID
WvInvalidateFrontRects(
    _In_reads_(Count) const RECT *Rects,
    _In_ ULONG Count)
{
    ULONG Width = g_WvShadowWidth;
    ULONG Height = g_WvShadowHeight;
    ULONG Stride = g_WvShadowPitch ? (g_WvShadowPitch / sizeof(ULONG)) : Width;
    ULONG i;

    if (!g_WvFront || !Width || !Height || !Rects || !Count)
        return;

    for (i = 0; i < Count; i++)
    {
        LONG Left = max(0L, Rects[i].left);
        LONG Top = max(0L, Rects[i].top);
        LONG Right = min((LONG)Width, Rects[i].right);
        LONG Bottom = min((LONG)Height, Rects[i].bottom);
        LONG y;

        if (Right <= Left || Bottom <= Top)
            continue;

        for (y = Top; y < Bottom; y++)
        {
            RtlFillMemory(&g_WvFront[(SIZE_T)y * Stride + (SIZE_T)Left],
                          (SIZE_T)(Right - Left) * sizeof(ULONG),
                          0xA5);
        }
    }
}

VOID
DxgkIntWvNoteApplicationContext(
    _In_ D3DKMT_HANDLE hContext,
    _In_ ULONG_PTR hWindow,
    _In_reads_opt_(VisibleRectCount) const RECT *VisibleRects,
    _In_ ULONG VisibleRectCount)
{
    ULONG Index;
    ULONG SlotIdx = WV_APPLICATION_CONTEXT_SLOTS;
    ULONG ClampedCount = 0;
    RECT Clamped[WV_APPLICATION_MAX_SUBRECTS];
    ULONG ModeW = g_WvShadowWidth ? g_WvShadowWidth : 1024;
    ULONG ModeH = g_WvShadowHeight ? g_WvShadowHeight : 768;
    ULONG i;
    BOOLEAN NeedDrain = FALSE;

    if (!hContext)
        return;

    if (VisibleRects && VisibleRectCount > 0)
    {
        for (i = 0; i < VisibleRectCount && ClampedCount < WV_APPLICATION_MAX_SUBRECTS; i++)
        {
            RECT R;
            R.left = max(0L, VisibleRects[i].left);
            R.top = max(0L, VisibleRects[i].top);
            R.right = min((LONG)ModeW, VisibleRects[i].right);
            R.bottom = min((LONG)ModeH, VisibleRects[i].bottom);
            if (R.right > R.left && R.bottom > R.top)
                Clamped[ClampedCount++] = R;
        }
    }

    WvLockApplicationContexts();
    for (Index = 0; Index < WV_APPLICATION_CONTEXT_SLOTS; Index++)
    {
        if (g_WvApplicationSlots[Index].hContext == hContext)
        {
            SlotIdx = Index;
            break;
        }
    }

    if (SlotIdx < WV_APPLICATION_CONTEXT_SLOTS)
    {
        WV_APP_CLIP_SLOT *Slot = &g_WvApplicationSlots[SlotIdx];

        if (ClampedCount == 0)
        {
            WvInvalidateFrontRects(Slot->Rects, Slot->RectCount);
            RtlZeroMemory(Slot, sizeof(*Slot));
            if (g_WvApplicationContextCount)
                g_WvApplicationContextCount--;
            KeReleaseMutex(&g_WvApplicationMutex, FALSE);
            return;
        }

        if (Slot->RectCount != ClampedCount ||
            RtlCompareMemory(Slot->Rects, Clamped, ClampedCount * sizeof(RECT)) !=
                ClampedCount * sizeof(RECT))
        {
            /* Invalida la region previa para repintar zonas descubiertas o
             * ventanas que pasaron por delante de la app 3D. */
            WvInvalidateFrontRects(Slot->Rects, Slot->RectCount);
            Slot->RectCount = ClampedCount;
            RtlCopyMemory(Slot->Rects, Clamped, ClampedCount * sizeof(RECT));
        }
        if (hWindow)
            Slot->hWindow = hWindow;

        KeReleaseMutex(&g_WvApplicationMutex, FALSE);
        return;
    }

    if (ClampedCount == 0)
    {
        KeReleaseMutex(&g_WvApplicationMutex, FALSE);
        return;
    }

    for (Index = 0; Index < WV_APPLICATION_CONTEXT_SLOTS; Index++)
    {
        if (!g_WvApplicationSlots[Index].hContext)
            break;
    }
    if (Index == WV_APPLICATION_CONTEXT_SLOTS)
    {
        KeReleaseMutex(&g_WvApplicationMutex, FALSE);
        return;
    }

    if (!g_WvApplicationContextCount && g_WvPresent.LastSubmittedFence)
        NeedDrain = TRUE;

    g_WvApplicationSlots[Index].hContext = hContext;
    g_WvApplicationSlots[Index].hWindow = hWindow;
    g_WvApplicationSlots[Index].RectCount = ClampedCount;
    RtlCopyMemory(g_WvApplicationSlots[Index].Rects, Clamped, ClampedCount * sizeof(RECT));
    g_WvApplicationContextCount++;
    DPRINT1("DxgKrnl: wvidpn: SHADOW recorta app ctx=0x%lx hwnd=%p sub=%lu (activos %lu)\n",
            (ULONG)hContext, (PVOID)hWindow, ClampedCount, g_WvApplicationContextCount);
    KeReleaseMutex(&g_WvApplicationMutex, FALSE);

    if (NeedDrain)
    {
        NTSTATUS Status = DxgkIntWaitForFence(g_WvPresent.NodeOrdinal,
                                              g_WvPresent.LastSubmittedFence,
                                              2000);
        DPRINT("DxgKrnl: wvidpn: primera app Present, drenado SHADOW fence=%lu -> 0x%lx\n",
               g_WvPresent.LastSubmittedFence, (ULONG)Status);
    }
}

VOID
DxgkIntWvReleaseApplicationContext(
    _In_ D3DKMT_HANDLE hContext)
{
    ULONG Index;

    if (!hContext)
        return;

    WvLockApplicationContexts();
    for (Index = 0; Index < WV_APPLICATION_CONTEXT_SLOTS; Index++)
    {
        if (g_WvApplicationSlots[Index].hContext != hContext)
            continue;

        WvInvalidateFrontRects(g_WvApplicationSlots[Index].Rects,
                               g_WvApplicationSlots[Index].RectCount);
        RtlZeroMemory(&g_WvApplicationSlots[Index], sizeof(g_WvApplicationSlots[Index]));
        if (g_WvApplicationContextCount)
            g_WvApplicationContextCount--;
        if (!g_WvApplicationContextCount && g_WvFront)
        {
            ULONG PitchBytes = g_WvShadowPitch ? g_WvShadowPitch : (g_WvShadowWidth * sizeof(ULONG));
            RtlFillMemory(g_WvFront, (SIZE_T)PitchBytes * g_WvShadowHeight, 0xA5);
        }
        DPRINT1("DxgKrnl: wvidpn: app ctx=0x%lx liberado, SHADOW %s\n",
                (ULONG)hContext, g_WvApplicationContextCount ? "mantiene recorte" : "sin recorte");
        break;
    }
    KeReleaseMutex(&g_WvApplicationMutex, FALSE);
}

VOID
DxgkIntWvReleaseApplicationWindow(
    _In_ ULONG_PTR hWindow)
{
    ULONG Index;
    BOOLEAN Released = FALSE;

    if (!hWindow)
        return;

    WvLockApplicationContexts();
    for (Index = 0; Index < WV_APPLICATION_CONTEXT_SLOTS; Index++)
    {
        if (!g_WvApplicationSlots[Index].hContext ||
            g_WvApplicationSlots[Index].hWindow != hWindow)
        {
            continue;
        }

        WvInvalidateFrontRects(g_WvApplicationSlots[Index].Rects,
                               g_WvApplicationSlots[Index].RectCount);
        RtlZeroMemory(&g_WvApplicationSlots[Index], sizeof(g_WvApplicationSlots[Index]));
        if (g_WvApplicationContextCount)
            g_WvApplicationContextCount--;
        Released = TRUE;
    }
    if (Released && !g_WvApplicationContextCount && g_WvFront)
    {
        ULONG PitchBytes = g_WvShadowPitch ? g_WvShadowPitch : (g_WvShadowWidth * sizeof(ULONG));
        RtlFillMemory(g_WvFront, (SIZE_T)PitchBytes * g_WvShadowHeight, 0xA5);
    }
    KeReleaseMutex(&g_WvApplicationMutex, FALSE);

    if (Released)
    {
        DPRINT1("DxgKrnl: wvidpn: ventana 3D hwnd=%p cerrada/oculta, area invalidada (activos %lu)\n",
                (PVOID)hWindow, g_WvApplicationContextCount);
    }
}

static
ULONG
WvSubtractRect(
    _In_ const RECT *Source,
    _In_ const RECT *Cut,
    _Out_writes_(4) PRECT Out)
{
    RECT Intersection;
    ULONG Count = 0;

    Intersection.left = max(Source->left, Cut->left);
    Intersection.top = max(Source->top, Cut->top);
    Intersection.right = min(Source->right, Cut->right);
    Intersection.bottom = min(Source->bottom, Cut->bottom);

    if (Intersection.left >= Intersection.right ||
        Intersection.top >= Intersection.bottom)
    {
        Out[0] = *Source;
        return 1;
    }

    if (Source->top < Intersection.top)
    {
        Out[Count].left = Source->left;
        Out[Count].top = Source->top;
        Out[Count].right = Source->right;
        Out[Count].bottom = Intersection.top;
        Count++;
    }
    if (Intersection.bottom < Source->bottom)
    {
        Out[Count].left = Source->left;
        Out[Count].top = Intersection.bottom;
        Out[Count].right = Source->right;
        Out[Count].bottom = Source->bottom;
        Count++;
    }
    if (Source->left < Intersection.left)
    {
        Out[Count].left = Source->left;
        Out[Count].top = Intersection.top;
        Out[Count].right = Intersection.left;
        Out[Count].bottom = Intersection.bottom;
        Count++;
    }
    if (Intersection.right < Source->right)
    {
        Out[Count].left = Intersection.right;
        Out[Count].top = Intersection.top;
        Out[Count].right = Source->right;
        Out[Count].bottom = Intersection.bottom;
        Count++;
    }
    return Count;
}

ULONG
DxgkIntWvGetShadowClipRects(
    _Out_writes_(Capacity) PRECT Rects,
    _In_ ULONG Capacity,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    ULONG Count = 1;
    ULONG App, Current;

    if (!Rects || !Capacity || !Width || !Height)
        return 0;

    Rects[0].left = 0;
    Rects[0].top = 0;
    Rects[0].right = (LONG)Width;
    Rects[0].bottom = (LONG)Height;

    WvLockApplicationContexts();
    for (App = 0; App < WV_APPLICATION_CONTEXT_SLOTS; App++)
    {
        ULONG Sub;

        if (!g_WvApplicationSlots[App].hContext)
            continue;

        for (Sub = 0; Sub < g_WvApplicationSlots[App].RectCount; Sub++)
        {
            const RECT *CutRect = &g_WvApplicationSlots[App].Rects[Sub];

            Current = 0;
            while (Current < Count)
            {
                RECT Parts[4];
                ULONG PartCount = WvSubtractRect(&Rects[Current], CutRect, Parts);
                ULONG Part;

                if (PartCount == 1 &&
                    RtlCompareMemory(&Parts[0], &Rects[Current], sizeof(RECT)) == sizeof(RECT))
                {
                    Current++;
                    continue;
                }
                if (Count - 1 + PartCount > Capacity)
                {
                    /* Si se llena el buffer de recorte, conservar la lista
                     * ya recortada en vez de abortar toda la presentacion. */
                    Current++;
                    continue;
                }

                if (PartCount == 0)
                {
                    Rects[Current] = Rects[Count - 1];
                    Count--;
                    continue;
                }

                Rects[Current] = Parts[0];
                for (Part = 1; Part < PartCount; Part++)
                    Rects[Count++] = Parts[Part];
                Current++;
            }
        }
    }
    KeReleaseMutex(&g_WvApplicationMutex, FALSE);
    return Count;
}

NTSTATUS
DxgkIntWvDestroyPresentation(VOID)
{
    NTSTATUS Status;

    WvLockScene();
    g_WvShadowGpuReady = FALSE;
    g_WvShadowGpuBlocked = TRUE;

    if (g_WvPresent.LastSubmittedFence)
    {
        Status = DxgkIntWaitForFence(g_WvPresent.NodeOrdinal,
                                     g_WvPresent.LastSubmittedFence,
                                     2000);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: wvidpn: teardown SHADOW sin fence confirmado: 0x%lx\n",
                    (ULONG)Status);
            KeReleaseMutex(&g_WvSceneMutex, FALSE);
            return Status;
        }
    }

    Status = DxgWddmDestroyShadowSurface(&g_WvPresent, &g_WvShadowAllocation);
    if (!NT_SUCCESS(Status))
    {
        KeReleaseMutex(&g_WvSceneMutex, FALSE);
        return Status;
    }
    Status = DxgWddmDestroyPresentContext(&g_WvPresent);
    if (NT_SUCCESS(Status))
    {
        g_WvPresentContext = NULL;
        g_WvNodeCtx[7] = NULL;
    }
    else
        DPRINT1("DxgKrnl: wvidpn: teardown contexto SHADOW fallo 0x%lx\n",
                (ULONG)Status);
    KeReleaseMutex(&g_WvSceneMutex, FALSE);
    return Status;
}

BOOLEAN
DxgkIntWvGetPrimaryInfo(
    _Out_opt_ PVOID *MiniportAllocation,
    _Out_opt_ PULONG SegmentId,
    _Out_opt_ PULONGLONG PhysicalAddress,
    _Out_opt_ PVOID *PrivateData,
    _Out_opt_ PULONG PrivateSize)
{
    if (!g_WvPrimaryForExp)
        return FALSE;

    if (MiniportAllocation)
        *MiniportAllocation = g_WvPrimaryForExp;
    if (SegmentId)
        *SegmentId = WV_PRIMARY_SEGMENT;
    if (PhysicalAddress)
        *PhysicalAddress = g_WvActiveScanBase;
    if (PrivateData)
        *PrivateData = g_WvPrimaryPrivateData;
    if (PrivateSize)
        *PrivateSize = g_WvPrimaryPrivateSize;
    return TRUE;
}

static KMUTEX g_WvApertureMutex;
static volatile LONG g_WvApertureMutexInit = 0;

static
VOID
WvEnsureApertureMutex(VOID)
{
    if (InterlockedCompareExchange(&g_WvApertureMutexInit, 1, 0) == 0)
        KeInitializeMutex(&g_WvApertureMutex, 0);
}

NTSTATUS
DxgkIntWvMapAperture(
    _In_opt_ PVOID hAllocation,
    _In_ PMDL Mdl,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    NTSTATUS Status;

    if (!g_MiniportDeviceContext || !g_WvPaging.hContext || !g_WvPaging.Buffer || !Mdl)
        return STATUS_DEVICE_NOT_READY;

    WvEnsureApertureMutex();
    KeWaitForSingleObject(&g_WvApertureMutex, Executive, KernelMode, FALSE, NULL);

    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
    Arg.MapApertureSegment.hDevice = g_WvPaging.hDevice;
    Arg.MapApertureSegment.hAllocation = hAllocation;
    Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
    Arg.MapApertureSegment.OffsetInPages = OffsetInPages;
    Arg.MapApertureSegment.NumberOfPages = NumberOfPages;
    Arg.MapApertureSegment.pMdl = Mdl;
    Arg.MapApertureSegment.Flags = 0;
    Arg.MapApertureSegment.MdlOffset = 0;

    Status = WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "map aperture");
    KeReleaseMutex(&g_WvApertureMutex, FALSE);
    return Status;
}

NTSTATUS
DxgkIntWvUnmapAperture(
    _In_opt_ PVOID hAllocation,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    NTSTATUS Status;

    if (!g_MiniportDeviceContext || !g_WvPaging.hContext || !g_WvPaging.Buffer)
        return STATUS_DEVICE_NOT_READY;

    WvEnsureApertureMutex();
    KeWaitForSingleObject(&g_WvApertureMutex, Executive, KernelMode, FALSE, NULL);

    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_UNMAP_APERTURE_SEGMENT;
    Arg.MapApertureSegment.hDevice = g_WvPaging.hDevice;
    Arg.MapApertureSegment.hAllocation = hAllocation;
    Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
    Arg.MapApertureSegment.OffsetInPages = OffsetInPages;
    Arg.MapApertureSegment.NumberOfPages = NumberOfPages;
    Arg.MapApertureSegment.pMdl = NULL;
    Arg.MapApertureSegment.Flags = 0;
    Arg.MapApertureSegment.MdlOffset = 0;

    Status = WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "unmap aperture");
    KeReleaseMutex(&g_WvApertureMutex, FALSE);
    return Status;
}

NTSTATUS
DxgkIntWvFillVram(
    _In_opt_ PVOID hAllocation,
    _In_ ULONG SegmentId,
    _In_ ULONGLONG SegmentAddress,
    _In_ SIZE_T FillSize)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    NTSTATUS Status;

    if (!g_MiniportDeviceContext || !g_WvPaging.hContext || !g_WvPaging.Buffer ||
        !hAllocation || FillSize == 0)
    {
        return STATUS_DEVICE_NOT_READY;
    }

    WvEnsureApertureMutex();
    KeWaitForSingleObject(&g_WvApertureMutex, Executive, KernelMode, FALSE, NULL);

    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_FILL;
    Arg.Fill.hAllocation = hAllocation;
    Arg.Fill.FillSize = FillSize;
    Arg.Fill.FillPattern = 0;
    Arg.Fill.Destination.SegmentId = SegmentId;
    Arg.Fill.Destination.SegmentAddress = SegmentAddress;

    Status = WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "fill vram");
    KeReleaseMutex(&g_WvApertureMutex, FALSE);
    return Status;
}

/* Cursor por hardware WDDM (structs WV_ARG_SETPOINTER* definidos arriba). */

#define WV_CURSOR_MAX_BYTES (64 * 64 * sizeof(ULONG))
static PVOID g_WvCursorBuffer = NULL;
static BOOLEAN g_WvCursorLoggedActive = FALSE;
static LONG g_WvCursorShapeFailLog = 0;
static LONG g_WvCursorPosFailLog = 0;

/* Los DDIs de cursor son PASSIVE_LEVEL. CDD puede llamar desde IRQL alto:
 * se conserva solo el ultimo estado y un worker lo aplica fuera de ese camino. */
typedef struct _WV_POINTER_WORK
{
    WORK_QUEUE_ITEM Item;
    KSPIN_LOCK Lock;
    volatile LONG Queued;
    volatile LONG ShapePending;
    volatile LONG PositionPending;
    ULONG ShapeFlags;
    UINT ShapeWidth;
    UINT ShapeHeight;
    UINT ShapePitch;
    UINT ShapeXHot;
    UINT ShapeYHot;
    INT PositionX;
    INT PositionY;
    BOOLEAN PositionVisible;
    PVOID ShapePixels[2];
} WV_POINTER_WORK;

static WV_POINTER_WORK g_WvPointerWork;
static volatile LONG g_WvPointerWorkState;

static
VOID
NTAPI
WvPointerWorkRoutine(
    _In_opt_ PVOID Parameter)
{
    UNREFERENCED_PARAMETER(Parameter);

    for (;;)
    {
        ULONG Flags = 0, Width = 0, Height = 0, Pitch = 0, XHot = 0, YHot = 0;
        INT X = 0, Y = 0;
        BOOLEAN Visible = FALSE, HasShape, HasPosition;
        PVOID ShapePixels = NULL;
        KIRQL OldIrql;

        KeAcquireSpinLock(&g_WvPointerWork.Lock, &OldIrql);
        HasShape = g_WvPointerWork.ShapePending != 0;
        HasPosition = g_WvPointerWork.PositionPending != 0;
        if (HasShape)
        {
            Flags = g_WvPointerWork.ShapeFlags;
            Width = g_WvPointerWork.ShapeWidth;
            Height = g_WvPointerWork.ShapeHeight;
            Pitch = g_WvPointerWork.ShapePitch;
            XHot = g_WvPointerWork.ShapeXHot;
            YHot = g_WvPointerWork.ShapeYHot;
            ShapePixels = g_WvPointerWork.ShapePixels[1];
            g_WvPointerWork.ShapePixels[1] = g_WvPointerWork.ShapePixels[0];
            g_WvPointerWork.ShapePixels[0] = ShapePixels;
            ShapePixels = g_WvPointerWork.ShapePixels[1];
            g_WvPointerWork.ShapePending = 0;
        }
        if (HasPosition)
        {
            X = g_WvPointerWork.PositionX;
            Y = g_WvPointerWork.PositionY;
            Visible = g_WvPointerWork.PositionVisible;
            g_WvPointerWork.PositionPending = 0;
        }
        if (!HasShape && !HasPosition)
        {
            g_WvPointerWork.Queued = 0;
            KeReleaseSpinLock(&g_WvPointerWork.Lock, OldIrql);
            break;
        }
        KeReleaseSpinLock(&g_WvPointerWork.Lock, OldIrql);

        if (HasShape)
        {
            (VOID)DxgkIntWvSetPointerShape(Flags, Width, Height, Pitch,
                                           ShapePixels, XHot, YHot);
        }
        if (HasPosition)
            (VOID)DxgkIntWvSetPointerPosition(X, Y, Visible);
    }
}

static
VOID
WvEnsurePointerWorkInitialized(VOID)
{
    if (KeGetCurrentIrql() > DISPATCH_LEVEL)
        return;

    if (InterlockedCompareExchange(&g_WvPointerWorkState, 1, 0) == 0)
    {
        KeInitializeSpinLock(&g_WvPointerWork.Lock);
        ExInitializeWorkItem(&g_WvPointerWork.Item, WvPointerWorkRoutine, NULL);
        g_WvPointerWork.ShapePixels[0] = ExAllocatePoolWithTag(NonPagedPool,
                                                               WV_CURSOR_MAX_BYTES,
                                                               WV_TAG);
        g_WvPointerWork.ShapePixels[1] = ExAllocatePoolWithTag(NonPagedPool,
                                                               WV_CURSOR_MAX_BYTES,
                                                               WV_TAG);
        if (!g_WvPointerWork.ShapePixels[0] || !g_WvPointerWork.ShapePixels[1])
        {
            if (g_WvPointerWork.ShapePixels[0])
                ExFreePoolWithTag(g_WvPointerWork.ShapePixels[0], WV_TAG);
            if (g_WvPointerWork.ShapePixels[1])
                ExFreePoolWithTag(g_WvPointerWork.ShapePixels[1], WV_TAG);
            g_WvPointerWork.ShapePixels[0] = NULL;
            g_WvPointerWork.ShapePixels[1] = NULL;
            InterlockedExchange(&g_WvPointerWorkState, 3);
        }
        else
        {
            InterlockedExchange(&g_WvPointerWorkState, 2);
        }
    }
    while (InterlockedCompareExchange(&g_WvPointerWorkState, 0, 0) == 1)
        YieldProcessor();
}

static
VOID
WvQueuePointerWork(VOID)
{
    KIRQL OldIrql;

    KeAcquireSpinLock(&g_WvPointerWork.Lock, &OldIrql);
    if (!g_WvPointerWork.Queued)
    {
        g_WvPointerWork.Queued = 1;
        ExQueueWorkItem(&g_WvPointerWork.Item, DelayedWorkQueue);
    }
    KeReleaseSpinLock(&g_WvPointerWork.Lock, OldIrql);
}

static
NTSTATUS
WvDeferPointerShape(
    _In_ ULONG Flags,
    _In_ UINT Width,
    _In_ UINT Height,
    _In_ UINT Pitch,
    _In_ const VOID *Pixels,
    _In_ UINT XHot,
    _In_ UINT YHot,
    _In_ SIZE_T CopyBytes)
{
    KIRQL OldIrql;

    if (InterlockedCompareExchange(&g_WvPointerWorkState, 0, 0) != 2)
        return STATUS_DEVICE_NOT_READY;

    KeAcquireSpinLock(&g_WvPointerWork.Lock, &OldIrql);
    RtlCopyMemory(g_WvPointerWork.ShapePixels[0], Pixels, CopyBytes);
    g_WvPointerWork.ShapeFlags = Flags;
    g_WvPointerWork.ShapeWidth = Width;
    g_WvPointerWork.ShapeHeight = Height;
    g_WvPointerWork.ShapePitch = Pitch;
    g_WvPointerWork.ShapeXHot = XHot;
    g_WvPointerWork.ShapeYHot = YHot;
    g_WvPointerWork.ShapePending = 1;
    KeReleaseSpinLock(&g_WvPointerWork.Lock, OldIrql);
    WvQueuePointerWork();
    return STATUS_PENDING;
}

static
NTSTATUS
WvDeferPointerPosition(
    _In_ INT X,
    _In_ INT Y,
    _In_ BOOLEAN Visible)
{
    KIRQL OldIrql;

    if (InterlockedCompareExchange(&g_WvPointerWorkState, 0, 0) != 2)
        return STATUS_DEVICE_NOT_READY;

    KeAcquireSpinLock(&g_WvPointerWork.Lock, &OldIrql);
    g_WvPointerWork.PositionX = Visible ? X : 0;
    g_WvPointerWork.PositionY = Visible ? Y : 0;
    g_WvPointerWork.PositionVisible = Visible;
    g_WvPointerWork.PositionPending = 1;
    KeReleaseSpinLock(&g_WvPointerWork.Lock, OldIrql);
    WvQueuePointerWork();
    return STATUS_PENDING;
}

NTSTATUS
DxgkIntWvSetPointerShape(
    _In_ ULONG Flags,
    _In_ UINT Width,
    _In_ UINT Height,
    _In_ UINT Pitch,
    _In_ const VOID *pPixels,
    _In_ UINT XHot,
    _In_ UINT YHot)
{
    WV_DDI SetShape;
    WV_ARG_SETPOINTERSHAPE Arg;
    DXGKRNL_LOCKSTATE LockState;
    SIZE_T CopyBytes;
    NTSTATUS Status;

    if (!DxgkMiniportIsWddm() || !g_WvBootDone || !g_MiniportDeviceContext ||
        InterlockedCompareExchange(&g_WvModesetInProgress, 0, 0) != 0)
        return STATUS_DEVICE_NOT_READY;

    SetShape = (WV_DDI)g_MiniportInitData.DxgkDdiSetPointerShape;
    if (!WvInMiniport(SetShape))
        return STATUS_NOT_SUPPORTED;

    if (!pPixels || Width == 0 || Height == 0 || Width > 64 || Height > 64)
        return STATUS_INVALID_PARAMETER;

    CopyBytes = (SIZE_T)Pitch * (SIZE_T)Height;
    if (CopyBytes == 0 || CopyBytes > WV_CURSOR_MAX_BYTES)
        return STATUS_INVALID_PARAMETER;

    if (KeGetCurrentIrql() > DISPATCH_LEVEL)
        return STATUS_DEVICE_NOT_READY;
    WvEnsurePointerWorkInitialized();
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
    {
        return WvDeferPointerShape(Flags, Width, Height, Pitch, pPixels,
                                   XHot, YHot, CopyBytes);
    }

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    if (InterlockedCompareExchange(&g_WvModesetInProgress, 0, 0) != 0)
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return STATUS_DEVICE_NOT_READY;
    }

    if (!g_WvCursorBuffer)
    {
        g_WvCursorBuffer = ExAllocatePoolWithTag(NonPagedPool,
                                                 WV_CURSOR_MAX_BYTES,
                                                 WV_TAG);
        if (!g_WvCursorBuffer)
        {
            DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }

    RtlCopyMemory(g_WvCursorBuffer, pPixels, CopyBytes);

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Flags = Flags;
    Arg.Width = Width;
    Arg.Height = Height;
    Arg.Pitch = Pitch;
    Arg.VidPnSourceId = 0;
    Arg.pPixels = g_WvCursorBuffer;
    Arg.XHot = XHot;
    Arg.YHot = YHot;

    Status = SetShape(g_MiniportDeviceContext, &Arg);

    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (NT_SUCCESS(Status))
    {
        if (!g_WvCursorLoggedActive)
        {
            g_WvCursorLoggedActive = TRUE;
            DPRINT1("DxgKrnl: wvidpn: cursor hardware activado (%ux%u pitch=%u flags=0x%lx hot=%u,%u)\n",
                    Width, Height, Pitch, Flags, XHot, YHot);
        }
    }
    else if (InterlockedIncrement(&g_WvCursorShapeFailLog) <= 4)
    {
        DPRINT1("DxgKrnl: wvidpn: DxgkDdiSetPointerShape fallo 0x%lx (%ux%u pitch=%u flags=0x%lx)\n",
                (ULONG)Status, Width, Height, Pitch, Flags);
    }

    return Status;
}

NTSTATUS
DxgkIntWvSetPointerPosition(
    _In_ INT X,
    _In_ INT Y,
    _In_ BOOLEAN Visible)
{
    WV_DDI SetPos;
    WV_ARG_SETPOINTERPOSITION Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!DxgkMiniportIsWddm() || !g_WvBootDone || !g_MiniportDeviceContext ||
        InterlockedCompareExchange(&g_WvModesetInProgress, 0, 0) != 0)
        return STATUS_DEVICE_NOT_READY;

    SetPos = (WV_DDI)g_MiniportInitData.DxgkDdiSetPointerPosition;
    if (!WvInMiniport(SetPos))
        return STATUS_NOT_SUPPORTED;

    if (KeGetCurrentIrql() > DISPATCH_LEVEL)
        return STATUS_DEVICE_NOT_READY;
    WvEnsurePointerWorkInitialized();
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return WvDeferPointerPosition(X, Y, Visible);

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.VidPnSourceId = 0;
    Arg.X = Visible ? X : 0;
    Arg.Y = Visible ? Y : 0;
    Arg.Flags = Visible ? 1 : 0;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    if (InterlockedCompareExchange(&g_WvModesetInProgress, 0, 0) != 0)
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return STATUS_DEVICE_NOT_READY;
    }
    Status = SetPos(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status) && InterlockedIncrement(&g_WvCursorPosFailLog) <= 4)
    {
        DPRINT1("DxgKrnl: wvidpn: DxgkDdiSetPointerPosition fallo 0x%lx (x=%d y=%d vis=%u)\n",
                (ULONG)Status, X, Y, (UINT)Visible);
    }

    return Status;
}



