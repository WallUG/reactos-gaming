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
#define DXGK_EXP_STRIPE_ROWS    32
#define DXGK_EXP_TARGET_ANY     0xFFFFFFFF   /* D3DDDI_ID_UNINITIALIZED */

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

/* Barras verticales de colores, con una franja blanca cada cuatro */
static
VOID
DxgkExpPaint(
    _In_ PVOID Context,
    _In_ UINT Width,
    _In_ UINT Height)
{
    static const ULONG Bars[8] =
    {
        0x00FFFFFF, 0x00FFFF00, 0x0000FFFF, 0x0000FF00,
        0x00FF00FF, 0x00FF0000, 0x000000FF, 0x00404040
    };
    PULONG Stripe;
    UINT Stride = Width * sizeof(ULONG);
    UINT X, Y, Row;

    Stripe = ExAllocatePoolWithTag(NonPagedPool,
                                   Stride * DXGK_EXP_STRIPE_ROWS,
                                   'pxED');
    if (!Stripe)
    {
        DPRINT1("DxgKrnl: sysdisp: sin memoria para la franja\n");
        return;
    }

    for (Y = 0; Y < Height; Y += DXGK_EXP_STRIPE_ROWS)
    {
        UINT Rows = min(DXGK_EXP_STRIPE_ROWS, Height - Y);
        BOOLEAN White = ((Y / DXGK_EXP_STRIPE_ROWS) % 4) == 3;

        for (Row = 0; Row < Rows; Row++)
        {
            for (X = 0; X < Width; X++)
            {
                Stripe[Row * Width + X] =
                    White ? 0x00FFFFFF : Bars[(X * 8) / Width];
            }
        }

        g_MiniportInitData.DxgkDdiSystemDisplayWrite(Context,
                                                     Stripe,
                                                     Width,
                                                     Rows,
                                                     Stride,
                                                     0,
                                                     Y);
    }

    ExFreePoolWithTag(Stripe, 'pxED');
    DPRINT1("DxgKrnl: sysdisp: barras pintadas (%ux%u)\n", Width, Height);
}

static
BOOLEAN
DxgkExpEnable(
    _In_ PVOID Context,
    _In_ ULONG TargetId)
{
    DXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags;
    UINT Width = 0, Height = 0;
    D3DDDIFORMAT Format = 0;
    NTSTATUS Status;

    RtlZeroMemory(&Flags, sizeof(Flags));

    DPRINT1("DxgKrnl: sysdisp: SystemDisplayEnable target 0x%lx...\n", TargetId);
    Status = g_MiniportInitData.DxgkDdiSystemDisplayEnable(Context,
                                                           TargetId,
                                                           &Flags,
                                                           &Width,
                                                           &Height,
                                                           &Format);
    DPRINT1("DxgKrnl: sysdisp: SystemDisplayEnable target 0x%lx -> 0x%lx, %ux%u formato %lu\n",
            TargetId, (ULONG)Status, Width, Height, (ULONG)Format);

    if (!NT_SUCCESS(Status))
        return FALSE;

    if (Width < 320 || Width > 8192 || Height < 200 || Height > 8192)
    {
        DPRINT1("DxgKrnl: sysdisp: resolucion no creible, no se pinta\n");
        return TRUE;
    }

    /* 21 = A8R8G8B8, 22 = X8R8G8B8: las barras estan en ese formato */
    if (Format != 21 && Format != 22)
        DPRINT1("DxgKrnl: sysdisp: formato inesperado, los colores saldran mal\n");

    DxgkExpPaint(Context, Width, Height);
    return TRUE;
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
    }

    /* Primero las salidas con monitor; despues, que elija el miniport */
    for (Index = 0; Index < Count; Index++)
    {
        if (Connected[Index] && DxgkExpEnable(Context, Children[Index].ChildUid))
            return;
    }

    if (DxgkExpEnable(Context, DXGK_EXP_TARGET_ANY))
        return;

    DPRINT1("DxgKrnl: sysdisp: ninguna salida acepto SystemDisplayEnable\n");
}
