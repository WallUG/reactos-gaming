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
/* Contexto de presentacion (no de sistema), aparte del de paginacion. */
static PVOID g_WvPresentContext;
static ULONG g_WvPresentNode;
static PULONG g_WvFront;
static ULONG g_WvShadowWidth;
static ULONG g_WvShadowHeight;
static BOOLEAN g_WvShadowTaken;

/*
 * La presentacion por frame (P1.1 del plan).
 *
 * En WDDM 1.x la presentacion por frame NO va por DxgkDdiPresent (que es la
 * superficie de D3D9/GDI) sino por el VidPn: el sistema llama a
 * DxgkDdiSetVidPnSourceAddress con la direccion de la fuente que hay que
 * escanear y el miniport hace el flip.  El driver de NVIDIA lo tiene asi
 * (nvlddm.cpp:3811, NvLDDM_SetVidPnSourceAddress, que llama a
 * CDisplayMgr::setVidPnSourceAddress, mmdmm.cpp:1001, la funcion que hace
 * el flip).
 *
 * DxgkDdiCommitVidPn NO se llama por frame: es el commit del modo, y el
 * driver reinicia los flips pendientes al principio (mmdmmDdi.cpp:2245,
 * resetPendingMmioFlips), asi que llamarlo en cada frame cancelaria el flip
 * que se acaba de pedir.
 *
 * Este repositorio solo llamaba a SetVidPnSourceAddress en el modo (con
 * Flags.ModeChange), nunca por frame: por eso el scanout lo hace la CPU (la
 * sombra se copia a la VRAM por PRAMIN).
 *
 * EL CAMINO QUE HOY FUNCIONA NO SE TOCA.  Se anade el camino de la GPU como
 * alternativa, con su propio criterio de activacion (WvGpuPresentUsable) y
 * con traza clara de que camino se esta usando.
 */
static BOOLEAN g_WvGpuPresentEnabled;    /* el camino por frame esta activo */
static BOOLEAN g_WvGpuPresentTried;      /* ya se ha evaluado el criterio */
static BOOLEAN g_WvGpuPresentDisabled;   /* el flip ha fallado: no se vuelve a intentar */
static ULONG g_WvGpuPresentFlips;        /* cuantos flips se han hecho */
static ULONG g_WvGpuPresentFence;        /* la ultima cerca que se ha visto */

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

/*
 * El contexto del sistema (del driver) que se le pasa al BuildPagingBuffer.
 */
PVOID
DxgkIntWvGetSystemContext(VOID)
{
    return g_WvPaging.hContext;
}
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
static PVOID g_WvPrimaryForExp;

/* Manda a la GPU lo que el miniport escribio en [Start, End) del buffer */
static ULONGLONG g_WvActiveScanBase = 0;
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
    LARGE_INTEGER Delay;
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
    if (g_WvPaging.NextFence < DXGK_PAGING_FENCE_BASE ||
        g_WvPaging.NextFence == 0xffffffffUL)
    {
        g_WvPaging.NextFence = DXGK_PAGING_FENCE_BASE;
    }
    Arg.SubmissionFenceId = ++g_WvPaging.NextFence;
    Arg.Flags = 1;
    Arg.NodeOrdinal = g_WvPaging.Node;
    Arg.EngineOrdinal = 0;

    /* El recurso, justo antes de mandarlo. */
    if (!g_WvBootDone && g_WvPaging.Private)
    {
        PULONG Pr = (PULONG)g_WvPaging.Private;

        DPRINT1("DxgKrnl: wvidpn:   el recurso antes del envio: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                Pr[0], Pr[1], Pr[2], Pr[3], Pr[4], Pr[5], Pr[6], Pr[7]);
    }

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    Status = Submit(Context, &Arg);
    KeLowerIrql(OldIrql);

    if (g_WvBootDone)
    {
        ULONG Wait;

        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: wvidpn: SubmitCommand %s [0x%lx, 0x%lx) cerca %lu FALLO 0x%lx\n",
                    What, Start, End, Arg.SubmissionFenceId, (ULONG)Status);
        }
        else
        {
            for (Wait = 0; Wait < 15; Wait++)
            {
                if ((LONG)(DxgkIntGetPagingCompletedFence() - Arg.SubmissionFenceId) >= 0)
                    break;
                Delay.QuadPart = -10000; /* 1 ms */
                KeDelayExecutionThread(KernelMode, FALSE, &Delay);
            }
            if ((LONG)(DxgkIntGetPagingCompletedFence() - Arg.SubmissionFenceId) < 0 &&
                DxgkIntDmaCompletedFence() != 0)
            {
                DPRINT1("DxgKrnl: wvidpn: la cerca %lu no llega en runtime: no se reutiliza el buffer de paginacion\n",
                        Arg.SubmissionFenceId);
                return STATUS_TIMEOUT;
            }
            if (DxgkIntFenceMoved(DxgkIntDmaCompletedFence()))
                DxgkIntFenceAdvanced();
        }
        return Status;
    }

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

    /*
     * El buffer de paginacion es GLOBAL y se reutiliza en cada pasada, asi
     * que no se puede volver a escribir encima mientras la GPU lo esta
     * leyendo.  La espera correcta es por la cerca (la que el driver pone en
     * la interrupcion DXGK_INTERRUPT_DMA_COMPLETED, dxgkrnlcb.c:2297), pero
     * el mecanismo de cerca del driver puede no existir en este adaptador.
     *
     * Por eso la espera es con degradacion segura, la misma que usa
     * DxgWddmWaitContextFence para el buffer de DMA del contexto:
     *
     *  - si la cerca avanza, se espera a la cerca de ESTE envio (la GPU ha
     *    terminado de leer el buffer) y se sigue sin esperar a ciegas,
     *  - si la cerca no avanza (o el driver no avisa de ninguna DMA
     *    completada), se mantiene la espera a ciegas de 200 ms, que es el
     *    comportamiento anterior, y se deja traza de por que.
     *
     * El tiempo total nunca es mayor que antes: 200 ms como maximo.
     */
    if (DxgkIntDmaCompletedFence() != 0 ||
        DxgkIntGetPagingCompletedFence() != 0)
    {
        NTSTATUS WaitStatus;

        WaitStatus = DxgkIntWaitForFence(g_WvPaging.Node,
                                         Arg.SubmissionFenceId,
                                         200);
        if (NT_SUCCESS(WaitStatus))
        {
            DPRINT1("DxgKrnl: wvidpn: la cerca %lu ha llegado: el buffer de paginacion se puede reutilizar\n",
                    Arg.SubmissionFenceId);
        }
        else
        {
            /* La espera de 200 ms ya se ha agotado. No se devuelve exito:
             * el llamador no puede volver a escribir ni desmontar el origen
             * como si la GPU hubiera terminado. */
            DPRINT1("DxgKrnl: wvidpn: la cerca %lu no ha llegado en 200 ms: el envio queda como fallido y el buffer no se reutiliza\n",
                    Arg.SubmissionFenceId);
            DxgkIntNotifyDump(What);
            return WaitStatus;
        }
    }
    else
    {
        DPRINT1("DxgKrnl: wvidpn: el driver no ha avisado de ninguna DMA completada: se mantiene la espera a ciegas de 200 ms (cerca %lu)\n",
                Arg.SubmissionFenceId);
        Delay.QuadPart = -2000000;  /* 200 ms en unidades de 100 ns */
        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    }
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
                {
                    NTSTATUS SubmitStatus;

                    SubmitStatus = WvSubmitPaging(Context, Start, Used, PrivateUsed, What);
                    if (!NT_SUCCESS(SubmitStatus))
                        return SubmitStatus;
                }
                else if (!g_WvBootDone)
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
 * WvGpuPresentUsable: el criterio de activacion del camino de presentacion por
 * frame de la GPU.
 *
 * Solo se activa si TODO esto se cumple:
 *
 *  1. que el miniport tenga las DDI del VidPn (SetVidPnSourceAddress y
 *     CommitVidPn),
 *  2. que el driver haya declarado el segmento de la fuente con una base y un
 *     tamano creibles (DXGKQAITYPE_QUERYSEGMENT): o sea, que el segmento de
 *     scanout es una superficie de VRAM de verdad y no una direccion
 *     provisional de este repositorio,
 *  3. que la GPU se haya ejecutado alguna vez (el Fill del driver salio),
 *  4. que la base del scanout este mapeada en la VRAM,
 *  5. que la cerca haya llegado al menos una vez (el driver avisa de DMA
 *     completadas): sin eso no hay forma de saber que la GPU ha terminado el
 *     frame anterior,
 *  6. que el primer flip de prueba no haya roto nada.
 *
 * Si algo falla se sigue con el camino de la CPU (el de hoy, que funciona en
 * la placa) y se dice en la traza cual ha fallado.
 */
static
BOOLEAN
WvGpuPresentUsable(
    _In_ PCSTR When)
{
    WV_DDI SetSourceAddress =
        (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress;
    WV_DDI Commit = (WV_DDI)g_MiniportInitData.DxgkDdiCommitVidPn;
    static volatile LONG WhyLogCount = 0;
    ULONG Fence;

    /* El motivo del "no" solo se dice unas pocas veces (el criterio se
     * vuelve a comprobar cada dos segundos). */
    if (InterlockedIncrement(&WhyLogCount) > 8)
        WhyLogCount = 8;

    if (g_WvGpuPresentDisabled)
    {
        if (WhyLogCount <= 8)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION (%s): el camino de la GPU esta deshabilitado (un flip anterior fallo)\n",
                    When);
        }
        return FALSE;
    }

    if (!WvInMiniport(SetSourceAddress) || !WvInMiniport(Commit))
    {
        if (WhyLogCount <= 8)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION (%s): el miniport no tiene las DDI del VidPn: se sigue con la CPU\n",
                    When);
        }
        return FALSE;
    }

    if (!DxgWddmIsDriverSegment(WV_PRIMARY_SEGMENT))
    {
        if (WhyLogCount <= 8)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION (%s): el driver no ha declarado el segmento %lu: se sigue con la CPU\n",
                    When, (ULONG)WV_PRIMARY_SEGMENT);
        }
        return FALSE;
    }

    if (!g_WvGpuReachable)
    {
        if (WhyLogCount <= 8)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION (%s): la GPU no ha ejecutado ningun comando: se sigue con la CPU\n",
                    When);
        }
        return FALSE;
    }

    if (!g_WvScanoutMapped)
    {
        if (WhyLogCount <= 8)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION (%s): la base del scanout no esta mapeada en la VRAM: se sigue con la CPU\n",
                    When);
        }
        return FALSE;
    }

    /* Solo una cerca del paginador habilita el flip: una cerca de usuario
     * no demuestra que el scanout este listo. */
    Fence = DxgkIntGetPagingCompletedFence();

    if (Fence == 0)
    {
        if (WhyLogCount <= 8)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION (%s): la cerca no ha llegado nunca (el driver no avisa de DMA completadas): se sigue con la CPU\n",
                    When);
        }
        return FALSE;
    }

    g_WvGpuPresentFence = Fence;
    return TRUE;
}

/*
 * DxgkIntWvPresentFrame: la presentacion por frame por el camino WDDM 1.x.
 *
 * Es un flip: SetVidPnSourceAddress con Flags = 0 (NO es un cambio de modo).
 * El driver lo ejecuta en CDisplayMgr::setVidPnSourceAddress (mmdmm.cpp:1001),
 * que programa el escaner para la direccion que se le pasa.
 *
 * OJO: el driver devuelve SIEMPRE STATUS_SUCCESS (nvlddm.cpp:3925: "The DDI
 * spec allows a return status of STATUS_SUCCESS only"), asi que un flip mal
 * hecho no se ve en el valor de retorno: por eso el llamante comprueba
 * despues que la VRAM sigue como estaba y desactiva el camino si no.
 */
NTSTATUS
DxgkIntWvPresentFrame(
    _In_ PVOID hAllocation,
    _In_ ULONG SegmentId,
    _In_ ULONGLONG SegmentAddress)
{
    WV_DDI SetSourceAddress =
        (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress;
    WV_ARG_SETVIDPNSOURCEADDRESS SourceArg;
    NTSTATUS Status;

    if (!WvInMiniport(SetSourceAddress))
        return STATUS_NOT_SUPPORTED;

    if (!hAllocation)
        return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(&SourceArg, sizeof(SourceArg));
    SourceArg.VidPnSourceId = 0;
    SourceArg.PrimarySegment = SegmentId;
    SourceArg.PrimaryAddress = SegmentAddress;
    SourceArg.hAllocation = hAllocation;
    /*
     * ContextCount = 0: el driver lee Context[0] (mmdmm.cpp:1008) pero solo
     * lo usa para el camino SLI y para el device, y con el WDDM 1.x clasico
     * no hay varios contextos en un flip.  Es lo mismo que se manda en el
     * modo (dxgwvidpn.c:1456), que es el camino que ya funciona.
     */
    SourceArg.ContextCount = 0;
    /* Flags = 0: NO es un cambio de modo, es un flip. */
    SourceArg.Flags = 0;

    Status = SetSourceAddress(g_MiniportDeviceContext, &SourceArg);

    DPRINT1("DxgKrnl: wvidpn: PRESENTACION: flip por frame: SetVidPnSourceAddress(0, segmento %lu, direccion 0x%llx, primaria %p) -> 0x%lx (flip %lu)\n",
            SegmentId, SegmentAddress, hAllocation, (ULONG)Status,
            g_WvGpuPresentFlips + 1);

    if (NT_SUCCESS(Status))
        g_WvGpuPresentFlips++;

    return Status;
}

/*
 * WvPresentFrameChecked: el flip por frame con la comprobacion de que la VRAM
 * sigue como estaba.  El driver no puede decir que el flip ha fallado (su
 * valor de retorno es siempre STATUS_SUCCESS), asi que la comprobacion es
 * sobre el contenido: si la palabra que hay en la base del scanout ha
 * cambiado sola, el flip ha tocado algo que no debia y el camino de la GPU se
 * desactiva para no tocar mas lo que funciona.
 */
static
BOOLEAN
WvPresentFrameChecked(
    _In_ PVOID hPrimary,
    _In_ ULONGLONG ScanBase)
{
    static volatile LONG CheckCount = 0;
    ULONG Before = 0;
    ULONG After;
    NTSTATUS Status;
    BOOLEAN DoCheck;

    if (!g_WvGpuPresentEnabled)
        return FALSE;

    /*
     * La comprobacion de la VRAM se hace en el **primer** flip (el de
     * prueba) y luego de vez en cuando (cada 64 flips): leer la VRAM por
     * PRAMIN en cada frame molestaria a la GPU (son tres lecturas con
     * esperas).
     */
    DoCheck = (InterlockedIncrement(&CheckCount) == 1) || ((CheckCount % 64) == 0);

    if (DoCheck)
        Before = DxgkIntProbeVramRead1(ScanBase);

    Status = DxgkIntWvPresentFrame(hPrimary, WV_PRIMARY_SEGMENT, ScanBase);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: wvidpn: PRESENTACION: el flip por frame ha fallado (0x%lx): se vuelve al camino de la CPU\n",
                (ULONG)Status);
        g_WvGpuPresentEnabled = FALSE;
        g_WvGpuPresentDisabled = TRUE;
        return FALSE;
    }

    if (DoCheck)
    {
        After = DxgkIntProbeVramRead1(ScanBase);
        if (After != Before)
        {
            DPRINT1("DxgKrnl: wvidpn: PRESENTACION: el flip por frame ha cambiado la VRAM (0x%lx -> 0x%lx): se vuelve al camino de la CPU\n",
                    Before, After);
            g_WvGpuPresentEnabled = FALSE;
            g_WvGpuPresentDisabled = TRUE;
            return FALSE;
        }
    }

    return TRUE;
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

        g_WvActiveScanBase = ScanBase;
        g_WvBootDone = TRUE;

        /*
         * El camino de presentacion por frame de la GPU.  Se decide UNA vez,
         * aqui, y no se cambia durante la sesion (salvo que un flip rompa
         * algo, en cuyo caso se vuelve al camino de la CPU para siempre).
         *
         * El camino de la CPU (copiar la sombra a la VRAM por PRAMIN) NO se
         * quita: es el que funciona en la placa.  Lo que se anade es el flip
         * por frame del VidPn, que es lo que hace el OS en WDDM 1.x cuando
         * hay un frame nuevo en la superficie de scanout.
         */
        if (!g_WvGpuPresentTried)
        {
            g_WvGpuPresentTried = TRUE;
            g_WvGpuPresentEnabled = WvGpuPresentUsable("arranque");
        }

        DPRINT1("DxgKrnl: wvidpn: PRESENTACION: camino %s, la sombra %p (%lux%lu) se copia a la VRAM por PRAMIN (via C), scanout en 0x%llx%s\n",
                g_WvGpuPresentEnabled ? "GPU (flip por frame con SetVidPnSourceAddress)" :
                                        "CPU (la GPU no puede: se avisa en la traza de arriba)",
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

            /*
             * El flip por frame: hay frame nuevo en la superficie de scanout,
             * asi que se le dice al driver que lo escanee (WDDM 1.x).  El
             * criterio de activacion se comprueba aqui tambien, porque la
             * cerca puede empezar a avanzar despues del arranque (y entonces
             * el camino de la GPU se vuelve valido).
             */
            if (Written && !g_WvGpuPresentDisabled)
            {
                if (g_WvGpuPresentEnabled)
                {
                    if (!WvGpuPresentUsable("cada frame"))
                    {
                        g_WvGpuPresentEnabled = FALSE;
                        DPRINT1("DxgKrnl: wvidpn: PRESENTACION: se vuelve al camino de la CPU\n");
                    }
                    else
                    {
                        WvPresentFrameChecked(hPrimary, ScanBase);
                    }
                }
                else if ((Tick % 64) == 0)
                {
                    /*
                     * Se vuelve a comprobar el criterio: puede que la cerca
                     * empiece a llegar despues del arranque (el driver avisa
                     * de las DMA completadas cuando quiere).
                     */
                    g_WvGpuPresentEnabled = WvGpuPresentUsable("reevaluacion");
                    if (g_WvGpuPresentEnabled)
                    {
                        DPRINT1("DxgKrnl: wvidpn: PRESENTACION: el camino de la GPU ya se puede usar: se empieza el flip por frame\n");
                    }
                }
            }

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
    ULONG ResultLen = 0;

    if (!g_WvShadow)
        return STATUS_DEVICE_NOT_READY;

    RtlZeroMemory(Shadow, sizeof(*Shadow));
    Shadow->Size = sizeof(*Shadow);
    Shadow->Bits = g_WvShadow;
    Shadow->Width = g_WvShadowWidth;
    Shadow->Height = g_WvShadowHeight;
    Shadow->Pitch = g_WvShadowWidth * 4;
    Shadow->BitsPerPixel = 32;
    Shadow->Frequency = 60;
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

    DPRINT1("DxgKrnl: wvidpn: win32k recibe la sombra %p (%lux%lu) pdo=%p desc='%ls'\n",
            g_WvShadow, g_WvShadowWidth, g_WvShadowHeight,
            Shadow->PhysicalDeviceObject, Shadow->DeviceDescription);
    return STATUS_SUCCESS;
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

BOOLEAN
DxgkIntWvGetPrimaryInfo(
    _Out_opt_ PVOID *MiniportAllocation,
    _Out_opt_ PULONG SegmentId,
    _Out_opt_ PULONGLONG PhysicalAddress)
{
    if (!g_WvPrimaryForExp)
        return FALSE;

    if (MiniportAllocation)
        *MiniportAllocation = g_WvPrimaryForExp;
    if (SegmentId)
        *SegmentId = WV_PRIMARY_SEGMENT;
    if (PhysicalAddress)
        *PhysicalAddress = g_WvActiveScanBase;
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

static
NTSTATUS
WvMapApertureLocked(
    _In_opt_ PVOID hAllocation,
    _In_ PMDL Mdl,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;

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

    return WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "map aperture");
}

static
NTSTATUS
WvUnmapApertureLocked(
    _In_opt_ PVOID hAllocation,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;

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

    return WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "unmap aperture");
}

NTSTATUS
DxgkIntWvMapAperture(
    _In_opt_ PVOID hAllocation,
    _In_ PMDL Mdl,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages)
{
    NTSTATUS Status;

    if (!g_MiniportDeviceContext || !g_WvPaging.hContext || !g_WvPaging.Buffer || !Mdl)
        return STATUS_DEVICE_NOT_READY;

    WvEnsureApertureMutex();
    KeWaitForSingleObject(&g_WvApertureMutex, Executive, KernelMode, FALSE, NULL);

    Status = WvMapApertureLocked(hAllocation, Mdl, OffsetInPages, NumberOfPages);

    KeReleaseMutex(&g_WvApertureMutex, FALSE);
    return Status;
}

NTSTATUS
DxgkIntWvUnmapAperture(
    _In_opt_ PVOID hAllocation,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages)
{
    NTSTATUS Status;

    if (!g_MiniportDeviceContext || !g_WvPaging.hContext || !g_WvPaging.Buffer)
        return STATUS_DEVICE_NOT_READY;

    WvEnsureApertureMutex();
    KeWaitForSingleObject(&g_WvApertureMutex, Executive, KernelMode, FALSE, NULL);

    Status = WvUnmapApertureLocked(hAllocation, OffsetInPages, NumberOfPages);

    KeReleaseMutex(&g_WvApertureMutex, FALSE);
    return Status;
}

/*
 * DxgkIntWvTransferPages: la copia de paginas del sistema a un segmento con
 * DXGK_OPERATION_TRANSFER.
 *
 * POR QUE TRANSFER Y NO MAP/UNMAP: el DXGK_OPERATION_MAP y el
 * DXGK_OPERATION_UNMAP no existen en WDDM 1.x (el enum del WDK 8.1,
 * d3dkmddi.h:2576, no los tiene) y el paginador del 365.19 solo acepta
 * TRANSFER, FILL, DISCARD_CONTENT, READ/WRITE_PHYSICAL,
 * MAP/UNMAP_APERTURE_SEGMENT, SPECIAL_LOCK_TRANSFER e INIT_CONTEXT_RESOURCE
 * (contrato WDDM 1.3: CNvLPager::buildPagingBuffer).  Cualquier otra
 * operacion devuelve STATUS_INVALID_PARAMETER, que el DDI del driver
 * convierte en STATUS_SUCCESS (nvlddm.cpp:2580), asi que la paginacion NO
 * se haria y no habria ningun error: el MAP/UNMAP no es el camino de este
 * driver.
 *
 * El contrato que espera (paginador WDDM 1.3)
 * es el del WDK 8.1: hAllocation, TransferOffset, TransferSize,
 * Source.SegmentId/SegmentAddress, Destination.SegmentId/SegmentAddress y
 * Flags.  El origen y el destino son segmentos (un MDL como origen solo se
 * admite en el SPECIAL_LOCK_TRANSFER).
 *
 * El origen (las paginas del sistema) se mapean antes en la apertura
 * (segmento 1), que es el segmento de RAM que el driver puede leer, y se
 * desmontan despues.  El destino es el segmento que se le pase.
 *
 * Si algo falla, no se cambia nada mas: el llamante mantiene su
 * comportamiento anterior.
 */
NTSTATUS
DxgkIntWvTransferPages(
    _In_opt_ PVOID hAllocation,
    _In_ PMDL Mdl,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages,
    _In_ ULONG DestinationSegmentId,
    _In_ ULONGLONG DestinationSegmentAddress)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    ULONGLONG ApertureOffset;
    SIZE_T Bytes;
    NTSTATUS Status;

    if (!g_MiniportDeviceContext || !g_WvPaging.hContext || !g_WvPaging.Buffer ||
        !Mdl || NumberOfPages == 0)
    {
        return STATUS_DEVICE_NOT_READY;
    }

    Bytes = NumberOfPages * PAGE_SIZE;

    WvEnsureApertureMutex();
    KeWaitForSingleObject(&g_WvApertureMutex, Executive, KernelMode, FALSE, NULL);

    /* Las paginas del sistema, en la apertura. */
    ApertureOffset = DxgWddmAllocApertureSpace(Bytes);

    Status = WvMapApertureLocked(hAllocation, Mdl, ApertureOffset / PAGE_SIZE,
                                 NumberOfPages);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: wvidpn: transfer: no se han podido mapar las paginas en la apertura (0x%llx): 0x%lx\n",
                ApertureOffset, (ULONG)Status);
        KeReleaseMutex(&g_WvApertureMutex, FALSE);
        return Status;
    }

    /* La copia. */
    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_TRANSFER;
    Arg.Transfer.hAllocation = hAllocation;
    Arg.Transfer.TransferOffset = 0;
    Arg.Transfer.TransferSize = Bytes;
    Arg.Transfer.Source.SegmentId = WV_APERTURE_SEGMENT;
    Arg.Transfer.Source.SegmentAddress = ApertureOffset;
    Arg.Transfer.Destination.SegmentId = DestinationSegmentId;
    Arg.Transfer.Destination.SegmentAddress = DestinationSegmentAddress;
    Arg.Transfer.Flags = WV_TRANSFER_START | WV_TRANSFER_END;
    Arg.Transfer.MdlOffset = 0;

    Status = WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "transfer a la VRAM");

    DPRINT1("DxgKrnl: wvidpn: transfer: %lu bytes de la apertura 0x%llx al segmento %lu en 0x%llx (alloc %p) -> 0x%lx\n",
            (ULONG)Bytes, ApertureOffset, DestinationSegmentId,
            DestinationSegmentAddress, hAllocation, (ULONG)Status);

    /* Solo se desmonta el origen cuando el envio y su fence han terminado.
     * En un timeout puede seguir vivo en la GPU: se conserva el mapeo (y se
     * deja traza de la fuga deliberada para no causar un uso despues de liberar). */
    if (NT_SUCCESS(Status))
    {
        WvUnmapApertureLocked(hAllocation, ApertureOffset / PAGE_SIZE, NumberOfPages);
    }
    else
    {
        DPRINT1("DxgKrnl: wvidpn: transfer fallido: el origen queda mapeado porque la GPU puede seguir leyendolo\n");
    }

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


