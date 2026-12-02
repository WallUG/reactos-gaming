/*
 * PROJECT:     ReactOS WDDM - dxgkrnl
 * PURPOSE:     Experimento: sacar imagen por el miniport sin VidPn
 *
 * Un miniport WDDM 1.2+ tiene dos DDI pensados para la pantalla de error
 * del sistema:
 *
 *   - DxgkDdiSystemDisplayEnable: pone la salida en un modo simple y dice
 *     su resolucion y su formato.
 *   - DxgkDdiSystemDisplayWrite: pinta un rectangulo de pixeles que se le
 *     da en memoria normal.
 *
 * No necesitan VidPn ni gestor de memoria de video. Este fichero los llama
 * despues de un DxgkDdiStartDevice correcto y pinta barras de colores. Si
 * el monitor las muestra, hay un camino corto para llevar el escritorio a
 * la salida del miniport con una superficie de sombra.
 *
 * ES UN EXPERIMENTO. Estos DDI estan pensados para un bugcheck: despues de
 * llamarlos Windows no vuelve a usar el miniport con normalidad. Aqui el
 * sistema sigue arrancando; no hay que dar por bueno el estado en que
 * queda el miniport.
 */

#include "dxgkrnl.h"
#include <debug.h>

/*
 * Las estructuras que rellena el miniport se declaran aqui con el layout
 * de WDDM 1.3 x86, en vez de fiarse del tamano que les de dispmprt.h (que
 * lleva campos de versiones posteriores).
 */
#include <pshpack4.h>
typedef struct _DXGK_EXP_CHILD_DESCRIPTOR
{
    ULONG ChildDeviceType;          /* 1 = salida de video */
    ULONG InterfaceTechnology;      /* D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY */
    ULONG MonitorOrientationAwareness;
    ULONG SupportsSdtvModes;
    ULONG HpdAwareness;
    ULONG AcpiUid;
    ULONG ChildUid;
} DXGK_EXP_CHILD_DESCRIPTOR;

typedef struct _DXGK_EXP_CHILD_STATUS
{
    ULONG Type;                     /* 1 = StatusConnection */
    ULONG ChildUid;
    UCHAR Connected;
    UCHAR Padding[23];              /* holgura para la union del miniport */
} DXGK_EXP_CHILD_STATUS;
#include <poppack.h>

C_ASSERT(sizeof(DXGK_EXP_CHILD_DESCRIPTOR) == 28);

#define DXGK_EXP_MAX_CHILDREN   16

ULONG g_DxgkConnectedTarget = 0;
ULONG g_DxgkChildCount = 0;

/* Un DDI solo se llama si apunta dentro de la imagen del miniport */
static
BOOLEAN
DxgkExpInMiniport(
    _In_opt_ PVOID Routine)
{
    PUCHAR Start;

    if (!Routine || !g_MiniportDriverObject)
        return FALSE;

    Start = (PUCHAR)g_MiniportDriverObject->DriverStart;

    return ((PUCHAR)Routine >= Start &&
            (PUCHAR)Routine < Start + g_MiniportDriverObject->DriverSize);
}

/*
 * DxgkIntSystemDisplayExperiment: enumera las salidas del miniport, mira
 * cuales tienen monitor y prueba SystemDisplayEnable en cada una.
 */
VOID
DxgkIntSystemDisplayExperiment(
    _In_ PVOID Context,
    _In_ ULONG NumberOfChildren)
{
    DXGK_EXP_CHILD_DESCRIPTOR Children[DXGK_EXP_MAX_CHILDREN + 1];
    BOOLEAN Connected[DXGK_EXP_MAX_CHILDREN];
    ULONG Count = 0;
    ULONG Index;
    NTSTATUS Status;

    g_DxgkChildCount = NumberOfChildren;
    DPRINT1("DxgKrnl: sysdisp: hijos %lu, Enable=%p Write=%p Relations=%p Status=%p\n",
            NumberOfChildren,
            g_MiniportInitData.DxgkDdiSystemDisplayEnable,
            g_MiniportInitData.DxgkDdiSystemDisplayWrite,
            g_MiniportInitData.DxgkDdiQueryChildRelations,
            g_MiniportInitData.DxgkDdiQueryChildStatus);

    if (!DxgkExpInMiniport(g_MiniportInitData.DxgkDdiSystemDisplayEnable) ||
        !DxgkExpInMiniport(g_MiniportInitData.DxgkDdiSystemDisplayWrite))
    {
        DPRINT1("DxgKrnl: sysdisp: el miniport no tiene SystemDisplayEnable/Write\n");
        return;
    }

    RtlZeroMemory(Children, sizeof(Children));
    RtlZeroMemory(Connected, sizeof(Connected));

    if (NumberOfChildren > DXGK_EXP_MAX_CHILDREN)
        NumberOfChildren = DXGK_EXP_MAX_CHILDREN;

    if (NumberOfChildren &&
        DxgkExpInMiniport(g_MiniportInitData.DxgkDdiQueryChildRelations))
    {
        /* El miniport rellena un descriptor por hijo; el ultimo queda a cero */
        Status = g_MiniportInitData.DxgkDdiQueryChildRelations(
                     Context,
                     (PDXGK_CHILD_DESCRIPTOR)Children,
                     (NumberOfChildren + 1) * sizeof(Children[0]));
        DPRINT1("DxgKrnl: sysdisp: QueryChildRelations -> 0x%lx\n", (ULONG)Status);

        if (NT_SUCCESS(Status))
            Count = NumberOfChildren;
    }

    for (Index = 0; Index < Count; Index++)
    {
        DXGK_EXP_CHILD_STATUS ChildStatus;

        DPRINT1("DxgKrnl: sysdisp: hijo %lu: tipo %lu tecnologia %ld hpd %lu acpi 0x%lx uid 0x%lx\n",
                Index,
                Children[Index].ChildDeviceType,
                (LONG)Children[Index].InterfaceTechnology,
                Children[Index].HpdAwareness,
                Children[Index].AcpiUid,
                Children[Index].ChildUid);

        if (Children[Index].ChildDeviceType != 1 ||
            !DxgkExpInMiniport(g_MiniportInitData.DxgkDdiQueryChildStatus))
        {
            continue;
        }

        RtlZeroMemory(&ChildStatus, sizeof(ChildStatus));
        ChildStatus.Type = 1;
        ChildStatus.ChildUid = Children[Index].ChildUid;

        Status = g_MiniportInitData.DxgkDdiQueryChildStatus(
                     Context,
                     (PDXGK_CHILD_STATUS)&ChildStatus,
                     FALSE);
        DPRINT1("DxgKrnl: sysdisp: hijo 0x%lx: QueryChildStatus -> 0x%lx, conectado %u\n",
                Children[Index].ChildUid, (ULONG)Status, (ULONG)ChildStatus.Connected);

        Connected[Index] = NT_SUCCESS(Status) && ChildStatus.Connected;
        if (Connected[Index] && !g_DxgkConnectedTarget)
            g_DxgkConnectedTarget = Children[Index].ChildUid;
    }

    /*
     * Hasta aqui llega lo que se reutiliza. DxgkDdiSystemDisplayEnable se
     * probo (14 de noviembre) en la salida con monitor y dejando elegir al
     * miniport: devuelve STATUS_NOT_SUPPORTED en los dos casos. No fija un
     * modo, busca la superficie que ya se esta mostrando (RVA 0x60288). El
     * codigo que lo llamaba y pintaba barras esta en el commit dd68c330328.
     */
    UNREFERENCED_PARAMETER(Connected);
}
