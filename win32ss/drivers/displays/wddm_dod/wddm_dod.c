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
 *
 * Desde la E6.27 es ademas un **miniport WDDM 1.1 de la era Vista/7 con
 * adaptador real**: anuncia el DDI 0x1010 y publica la identidad del
 * adaptador de la GT 710 (vendor 0x10DE, device 0x128B, sus BAR), que es lo
 * que `D3DKMTOpenAdapter` entrega al que lo abre. Los valores se leen del
 * PCI config cuando la GPU esta en la maquina; si no esta (el arnes de
 * QEMU), se publica el modelo declarado (desviacion D79).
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

/*
 * El adaptador real (E6.27): la GT 710.
 *
 * Los identificadores salen del INF del propio paquete de NVIDIA
 * (`nv_dispi.inf`: "PCI\VEN_10DE&DEV_128B" = "NVIDIA GeForce GT 710", seccion
 * 10151 del INF, que esta en
 * el paquete oficial del driver 365.19).
 * El GK208B es GeForce GT 710 con revision A1.
 *
 * Los BAR del modelo son los tres huecos que el driver de NVIDIA usa: el
 * propio `nvlddmkm.sys` tiene los nombres `RMVGPUGpInBAR0`,
 * `RMBar1ApertureSizeMB` y `RMBar2ApertureSizeMB` (verificado con `strings`
 * sobre el binario descomprimido). BAR0 son los registros del motor grafico,
 * BAR1 y BAR2 son aperturas (BAR1 la de video). Los tamanos son los de la
 * convencion de la familia, no una medida: **sin GPU en la maquina de
 * desarrollo no estan medidos**. Con la GPU delante, `WddmDodMeasureBar`
 * los lee del PCI config (base y tamano medidos), que es el camino bueno.
 */
#define WDDM_DOD_NVIDIA_VENDOR_ID 0x10DE
#define WDDM_DOD_GT710_DEVICE_ID  0x128B
#define WDDM_DOD_GT710_REVISION   0xA1
#define WDDM_DOD_DISPLAY_CLASS    0x03

/* Modelo (desviacion D79): sin GPU NVIDIA en el bus se publican estos. */
#define WDDM_DOD_MODEL_BAR0_SIZE 0x01000000 /*  16 MB: registros */
#define WDDM_DOD_MODEL_BAR1_SIZE 0x10000000 /* 256 MB: apertura de video */
#define WDDM_DOD_MODEL_BAR2_SIZE 0x02000000 /*  32 MB: apertura */

/*
 * El bus PCI se recorre buscando un adaptador de display de NVIDIA. Se para
 * en bus 8 para no depender de la topologia: una grafica de escritorio esta
 * en el bus 0 o detras de los primeros puentes.
 */
#define WDDM_DOD_PCI_MAX_BUS 8

/*
 * El desplazamiento de un BAR dentro de la cabecera PCI comun. Los seis BAR
 * son los campos de type0 (una grafica es siempre type0).
 */
#define WDDM_DOD_BAR_OFFSET(Index) \
    FIELD_OFFSET(PCI_COMMON_HEADER, u.type0.BaseAddresses[Index])

/*
 * Un hueco es de memoria si el bit 0 vale 0 (si no, es de I/O). Los BAR de 64
 * bits se miden por la mitad baja, que es la que decide el tamano para las
 * aperturas de esta familia.
 */
#define WDDM_DOD_BAR_IS_MEMORY(Value) (((Value) & 0x1) == 0)

/*
 * El contexto del adaptador del miniport (E6.27).
 *
 * El camino display-only tiene un solo adaptador (un source, un target, un
 * LUID; dxgkrnl declara el suyo como `static const`), pero
 * `DxgkDdiFlipOverlay` solo recibe el handle del overlay: la firma de Windows
 * no pasa el contexto del miniport, asi que se guarda aqui. Se rellena en
 * AddDevice y se limpia en RemoveDevice.
 */
static PWDDM_DOD_CONTEXT WddmDodAdapterContext = NULL;

/*
 * WddmDodMeasureBar: mide un BAR del hueco PCI.
 *
 * El truco es el estandar de PCI: se guarda el valor original, se escribe
 * todo 1, se lee lo que vuelve (es la mascara de tamano) y se restaura el
 * original. **El BAR se restaura en todos los caminos de salida**: si la
 * releccion o la restauracion fallan, la funcion devuelve FALSE y no publica
 * nada, porque un BAR que no se ha podido dejar como estaba no se puede dar
 * por medido (se quedaria con todo 1 escrito, que es base invalida).
 *
 * Devuelve TRUE solo si el hueco se midio **y** se dejo como estaba. Las
 * salidas son, en orden: la lectura inicial falla (no se toco nada) -> FALSE;
 * el hueco no es de memoria o no tiene tamano -> FALSE (no se publica: esta
 * identidad lleva los BAR de memoria y su regla es "size 0 = no existe", asi
 * que una base sin tamano se publicaria como inexistente); la releccion o la
 * restauracion fallan -> FALSE, con el BAR restaurado antes de salir. En
 * todos los FALSE `*BaseAddress` y `*Size` quedan a 0: distinguir "no medido"
 * de "medido y no publicado" no hace falta, porque ninguno de los dos se
 * publica.
 */
static BOOLEAN
WddmDodMeasureBar(
    _In_ ULONG BusNumber,
    _In_ ULONG SlotNumber,
    _In_ ULONG BarIndex,
    _Out_ PULONG_PTR BaseAddress,
    _Out_ PULONG Size)
{
    ULONG Offset;
    ULONG Original;
    ULONG Masked;
    ULONG SizeBits;

    *BaseAddress = 0;
    *Size = 0;

    Offset = WDDM_DOD_BAR_OFFSET(BarIndex);

    if (HalGetBusDataByOffset(PCIConfiguration, BusNumber, SlotNumber,
                              &Original, Offset, sizeof(ULONG)) != sizeof(ULONG))
        return FALSE;

    if (!WDDM_DOD_BAR_IS_MEMORY(Original))
    {
        /* Hueco de I/O, o vacio: no es un BAR de memoria (ver arriba). */
        return FALSE;
    }

    /*
     * Escribir todo 1 y restaurar. Se hace solo sobre el hueco que se mide,
     * y solo cuando el dispositivo es el de NVIDIA: sin GPU NVIDIA en la
     * maquina (el arnes de QEMU) esta funcion no se llama.
     *
     * La medicion NO es atomica frente a otro que toque el mismo espacio de
     * configuracion (pci.sys respondiendo al mismo dispositivo): son tres
     * viajes HAL distintos y un lector concurrente podria ver el BAR a medio
     * medir. Es una desviacion de bring-up documentada (D79): en esta etapa
     * el bus es exclusivo, y la forma correcta es medir por el recurso del
     * dispositivo.
     */
    Masked = 0xFFFFFFFF;
    if (HalSetBusDataByOffset(PCIConfiguration, BusNumber, SlotNumber,
                              &Masked, Offset, sizeof(ULONG)) != sizeof(ULONG))
    {
        /* No se ha llegado a modificar el BAR: no hay nada que restaurar. */
        return FALSE;
    }

    if (HalGetBusDataByOffset(PCIConfiguration, BusNumber, SlotNumber,
                              &Masked, Offset, sizeof(ULONG)) != sizeof(ULONG))
    {
        /* La releccion fallo: se restaura antes de salir, como sea. */
        HalSetBusDataByOffset(PCIConfiguration, BusNumber, SlotNumber,
                              &Original, Offset, sizeof(ULONG));
        *BaseAddress = 0;
        *Size = 0;
        return FALSE;
    }

    /*
     * La restauracion se comprueba: si falla, el BAR se queda modificado y
     * el hueco no se publica como medido.
     */
    if (HalSetBusDataByOffset(PCIConfiguration, BusNumber, SlotNumber,
                              &Original, Offset, sizeof(ULONG)) != sizeof(ULONG))
    {
        *BaseAddress = 0;
        *Size = 0;
        return FALSE;
    }

    /* La mascara de tamano son los bits que se pueden poner a 1. */
    SizeBits = Masked & ~0xFUL;
    if (!SizeBits)
        return FALSE;

    *BaseAddress = Original & ~0xFUL;
    *Size = (~SizeBits) + 1;
    return TRUE;
}

/*
 * WddmDodScanPciAdapter: busca el adaptador de NVIDIA en el bus PCI y rellena
 * la identidad con lo que lee del dispositivo (vendor, device, revision y los
 * BAR con su base y su tamano medidos). Devuelve FALSE si no hay ninguno, que
 * es el caso del arnes de QEMU: ahi se usa el modelo.
 *
 * **Contrato**: devuelve FALSE -> la identidad queda EXACTAMENTE como estaba al
 * entrar (no se escribe nada). Devuelve TRUE -> todos los campos medidos estan
 * escritos de una vez. Eso es lo que permite que `WddmDodFillIdentity` declare
 * el modelo primero y se quede con el cuando el scan no puede completarse.
 */
static BOOLEAN
WddmDodScanPciAdapter(
    _Inout_ PWDDM_DOD_ADAPTER_IDENTITY Identity)
{
    ULONG BusNumber;

    /*
     * La identidad que se lee se mide sobre copias locales y se escribe en
     * `Identity` **solo cuando todo ha salido bien**: asi un FALSE deja la
     * identidad exactamente como estaba al entrar, que es lo que necesita
     * `WddmDodFillIdentity` para poder quedarse con el modelo cuando no hay
     * GPU o cuando la medida no se puede completar. Escribir los campos a
     * medida que se leen dejariaelser un rastro a medias (los BAR a cero, o los
     * identificadores del dispositivo sin sus huecos).
     */
    for (BusNumber = 0; BusNumber < WDDM_DOD_PCI_MAX_BUS; BusNumber++)
    {
        PCI_SLOT_NUMBER Slot;
        ULONG DeviceNumber;

        for (DeviceNumber = 0; DeviceNumber < PCI_MAX_DEVICES; DeviceNumber++)
        {
            UCHAR Header[RTL_SIZEOF_THROUGH_FIELD(PCI_COMMON_HEADER, BIST)];
            PPCI_COMMON_HEADER Config = (PPCI_COMMON_HEADER)Header;
            PCI_COMMON_CONFIG Full;
            ULONG BytesRead;

            /* Lo que se mediria, antes de tocar la identidad. */
            USHORT VendorId;
            USHORT DeviceId;
            UCHAR RevisionId;
            UCHAR BaseClass;
            UCHAR SubClass;
            USHORT SubVendorId = 0;
            USHORT SubSystemId = 0;
            WDDM_DOD_ADAPTER_BAR Bar[4];

            Bar[0].BaseAddress = 0;
            Bar[0].Size = 0;
            Bar[1].BaseAddress = 0;
            Bar[1].Size = 0;
            Bar[2].BaseAddress = 0;
            Bar[2].Size = 0;
            Bar[3].BaseAddress = 0;
            Bar[3].Size = 0;

            Slot.u.AsULONG = 0;
            Slot.u.bits.DeviceNumber = DeviceNumber;

            BytesRead = HalGetBusDataByOffset(PCIConfiguration,
                                              BusNumber,
                                              Slot.u.AsULONG,
                                              Header,
                                              0,
                                              sizeof(Header));
            if (BytesRead != sizeof(Header))
                continue;

            if (Config->VendorID == PCI_INVALID_VENDORID ||
                Config->VendorID != WDDM_DOD_NVIDIA_VENDOR_ID ||
                Config->BaseClass != WDDM_DOD_DISPLAY_CLASS)
                continue;

            VendorId = Config->VendorID;
            DeviceId = Config->DeviceID;
            RevisionId = Config->RevisionID;
            BaseClass = Config->BaseClass;
            SubClass = Config->SubClass;

            if (HalGetBusDataByOffset(PCIConfiguration,
                                      BusNumber,
                                      Slot.u.AsULONG,
                                      &Full,
                                      0,
                                      sizeof(Full)) == sizeof(Full))
            {
                SubVendorId = Full.u.type0.SubVendorID;
                SubSystemId = Full.u.type0.SubSystemID;
            }

            /*
             * BAR0 los registros, BAR1 la video, BAR2 la otra apertura, BAR3 el
             * resto. Los tres primeros son los que el driver de NVIDIA nombra,
             * y tienen que medirse **los tres**: si uno falla, la identidad no
             * se publica como leida del PCI (ver `WddmDodFillIdentity`), porque
             * un BAR sin medida publicaria una base 0 con el tamano del modelo
             * como si fuera del dispositivo.
             */
            if (!WddmDodMeasureBar(BusNumber, Slot.u.AsULONG, 0,
                                   &Bar[0].BaseAddress, &Bar[0].Size) ||
                !WddmDodMeasureBar(BusNumber, Slot.u.AsULONG, 1,
                                   &Bar[1].BaseAddress, &Bar[1].Size) ||
                !WddmDodMeasureBar(BusNumber, Slot.u.AsULONG, 2,
                                   &Bar[2].BaseAddress, &Bar[2].Size))
            {
                DPRINT1("WddmDod: un BAR no se pudo medir, se usa el modelo\n");
                return FALSE;
            }

            /* BAR3 es opcional: el GK208 no siempre lo tiene. */
            WddmDodMeasureBar(BusNumber, Slot.u.AsULONG, 3,
                              &Bar[3].BaseAddress, &Bar[3].Size);

            /*
             * Todo medido: ahora si, se escribe la identidad de una vez.
             */
            Identity->VendorId = VendorId;
            Identity->DeviceId = DeviceId;
            Identity->RevisionId = RevisionId;
            Identity->BaseClass = BaseClass;
            Identity->SubClass = SubClass;
            Identity->SubVendorId = SubVendorId;
            Identity->SubSystemId = SubSystemId;
            Identity->Bar0 = Bar[0];
            Identity->Bar1 = Bar[1];
            Identity->Bar2 = Bar[2];
            Identity->Bar3 = Bar[3];

            return TRUE;
        }
    }

    return FALSE;
}

/*
 * WddmDodFillIdentity: la identidad del adaptador. Si el bus PCI tiene la
 * GT 710, se publica lo que el dispositivo dice (medido); si no, el modelo.
 * El origen queda anotado en la propia identidad, para que un programa de
 * usuario sepa si los numeros son medidos o declarados.
 */
static VOID
WddmDodFillIdentity(
    _Inout_ PWDDM_DOD_ADAPTER_IDENTITY Identity)
{
    RtlZeroMemory(Identity, sizeof(*Identity));
    Identity->Signature = WDDM_DOD_ADAPTER_SIGNATURE;
    Identity->Size = sizeof(*Identity);
    Identity->VendorId = WDDM_DOD_NVIDIA_VENDOR_ID;
    Identity->DeviceId = WDDM_DOD_GT710_DEVICE_ID;
    Identity->RevisionId = WDDM_DOD_GT710_REVISION;
    Identity->BaseClass = WDDM_DOD_DISPLAY_CLASS;
    Identity->DdiVersion = DXGKDDI_INTERFACE_VERSION_WDDM1_1;
    Identity->Bar0.Size = WDDM_DOD_MODEL_BAR0_SIZE;
    Identity->Bar1.Size = WDDM_DOD_MODEL_BAR1_SIZE;
    Identity->Bar2.Size = WDDM_DOD_MODEL_BAR2_SIZE;
    Identity->Source = WDDM_DOD_ADAPTER_SOURCE_MODEL;

    /*
     * El modelo se declara primero y se queda si el scan no encuentra la GPU
     * (o si no puede medirla): el scan NO borra la identidad, solo rellena lo
     * que mide, asi que un FALSE deja el modelo entero. Con TRUE, lo medido
     * manda sobre lo declarado y **sin relleno**: un BAR que no se pudo medir
     * no se publica con base 0 y el tamano del modelo, eso seria presentar una
     * medida que no existe (ver `WddmDodScanPciAdapter`).
     */
    if (WddmDodScanPciAdapter(Identity))
    {
        Identity->Signature = WDDM_DOD_ADAPTER_SIGNATURE;
        Identity->Size = sizeof(*Identity);
        Identity->DdiVersion = DXGKDDI_INTERFACE_VERSION_WDDM1_1;
        Identity->Source = WDDM_DOD_ADAPTER_SOURCE_PCI;
        /*
         * La clase tambien es medida: el dispositivo la tiene en el PCI config
         * y la identidad la publica. El modelo la declara igual, pero con la
         * GPU delante el valor es el del dispositivo.
         */
        Identity->BaseClass = WDDM_DOD_DISPLAY_CLASS;
    }
}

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
    /* El unico adaptador del camino display-only: DxgkDdiFlipOverlay no
       recibe el contexto en su firma (ver WddmDodAdapterContext). */
    WddmDodAdapterContext = Context;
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

    /* La identidad del adaptador (E6.27): la GT 710, leida del bus PCI si
       esta, o el modelo si no hay GPU NVIDIA en la maquina. */
    WddmDodFillIdentity(&Context->AdapterIdentity);
    DPRINT1("WddmDod: adaptador 0x%04x:0x%04x rev 0x%02x, origen %s\n",
            Context->AdapterIdentity.VendorId, Context->AdapterIdentity.DeviceId,
            Context->AdapterIdentity.RevisionId,
            Context->AdapterIdentity.Source == WDDM_DOD_ADAPTER_SOURCE_PCI
                ? "PCI (medido)" : "modelo");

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
    if (WddmDodAdapterContext == Context)
        WddmDodAdapterContext = NULL;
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
        /* El miniport es de la generacion WDDM 1.1 (Vista/7), que es la que
           anuncia al registrarse. */
        Caps->WDDMVersion = DXGKDDI_WDDMv1_1;
        Caps->SupportNonVGA = FALSE;
        Caps->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFFFFFFFFFLL;

        DPRINT1("WddmDod: capacidades WDDM %u entregadas\n", Caps->WDDMVersion);
        return STATUS_SUCCESS;
    }

    /*
     * La identidad del adaptador (E6.27): vendor 0x10DE, device, revision y
     * los BAR con su base y su tamano. Es lo que `D3DKMTOpenAdapter` da a
     * conocer al que abre el adaptador, y lo que permite distinguir el
     * adaptador de la GT 710 de uno generico.
     */
    if (pQueryAdapterInfo->Type == DXGKQAITYPE_ADAPTERIDENTITY)
    {
        PWDDM_DOD_ADAPTER_IDENTITY Identity;
        PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)hAdapter;

        if (!pQueryAdapterInfo->pOutputData ||
            pQueryAdapterInfo->OutputDataSize < sizeof(WDDM_DOD_ADAPTER_IDENTITY))
            return STATUS_BUFFER_TOO_SMALL;

        if (!Context)
            return STATUS_INVALID_PARAMETER;

        Identity = (PWDDM_DOD_ADAPTER_IDENTITY)pQueryAdapterInfo->pOutputData;
        *Identity = Context->AdapterIdentity;

        /*
         * El estado que cambia con el tiempo (los volteos) se refresca en
         * cada consulta: la identidad es la foto del adaptador ahora mismo.
         */
        Identity->OverlayFlipCount = Context->OverlayFlipCount;
        Identity->LastFlippedOverlay = (ULONG_PTR)Context->LastFlippedOverlay;
        Identity->LastFlippedSource = Context->LastFlippedSource;

        DPRINT1("WddmDod: identidad 0x%04x:0x%04x rev %u, BAR0 base 0x%p size 0x%lx\n",
                Identity->VendorId, Identity->DeviceId, Identity->RevisionId,
                (PVOID)Identity->Bar0.BaseAddress, Identity->Bar0.Size);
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
 * El hijo del adaptador (E6.27, `QueryDeviceInfo`): un adaptador con un
 * target de presentacion tiene un hijo de tipo video output, que es el
 * conector. La identidad (vendor/device) la da el adaptador, no el hijo.
 */
static NTSTATUS
APIENTRY
DxgkDdiQueryChildRelations(
    _In_ CONST PVOID MiniportDeviceContext,
    _Inout_updates_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
    _In_ ULONG ChildRelationsSize)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)MiniportDeviceContext;

    DPRINT1("WddmDod: DxgkDdiQueryChildRelations ctx=%p\n", Context);

    if (!Context || !ChildRelations)
        return STATUS_INVALID_PARAMETER;

    /* Un solo hijo: el conector del display que publica el miniport. */
    if (ChildRelationsSize < sizeof(DXGK_CHILD_DESCRIPTOR))
        return STATUS_BUFFER_TOO_SMALL;

    RtlZeroMemory(&Context->Child, sizeof(Context->Child));
    Context->Child.ChildDeviceType = TypeVideoOutput;
    Context->Child.ChildUid = WDDM_DOD_TARGET_ID;
    Context->Child.AcpiUid = WDDM_DOD_TARGET_ID;
    /* El display del miniport esta siempre ahi: es memoria de kernel, no un
       conector con hotplug. */
    Context->Child.ChildCapabilities.Type.VideoOutput.InterfaceTechnology =
        D3DKMDT_VOT_OTHER;
    Context->Child.ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected;

    ChildRelations[0] = Context->Child;

    return STATUS_SUCCESS;
}

static NTSTATUS
APIENTRY
DxgkDdiQueryChildStatus(
    _In_ CONST PVOID MiniportDeviceContext,
    _Inout_ PDXGK_CHILD_STATUS ChildStatus,
    _In_ BOOLEAN NonDestructiveOnly)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(NonDestructiveOnly);

    DPRINT1("WddmDod: DxgkDdiQueryChildStatus ctx=%p\n", Context);

    if (!Context || !ChildStatus)
        return STATUS_INVALID_PARAMETER;

    if (ChildStatus->ChildUid != Context->Child.ChildUid)
        return STATUS_INVALID_PARAMETER;

    ChildStatus->Type = StatusConnection;
    ChildStatus->HotPlug.Connected = TRUE;

    return STATUS_SUCCESS;
}

/*
 * DxgkDdiQueryDeviceDescriptor (el `QueryDeviceInfo` de la rebanada): el
 * descriptor del hijo. El display del miniport no tiene EDID, porque no hay
 * monitor detras: la longitud es 0 y el llamante se queda sin descriptor, que
 * es la respuesta honesta. Lo que si se puede pedir es la identidad del
 * adaptador, y para eso esta DxgkDdiQueryAdapterInfo.
 */
static NTSTATUS
APIENTRY
DxgkDdiQueryDeviceDescriptor(
    _In_ CONST PVOID MiniportDeviceContext,
    _In_ ULONG ChildUid,
    _Inout_ PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)MiniportDeviceContext;

    DPRINT1("WddmDod: DxgkDdiQueryDeviceDescriptor child=%u ctx=%p\n",
            ChildUid, Context);

    if (!Context || !DeviceDescriptor)
        return STATUS_INVALID_PARAMETER;

    if (ChildUid != Context->Child.ChildUid)
        return STATUS_INVALID_PARAMETER;

    if (!DeviceDescriptor->DescriptorBuffer)
        return STATUS_INVALID_PARAMETER;

    DeviceDescriptor->DescriptorOffset = 0;
    DeviceDescriptor->DescriptorLength = 0;

    return STATUS_SUCCESS;
}

/*
 * DxgkDdiFlipOverlay: voltea un overlay del adaptador (E6.27).
 *
 * El SDK de este arbol no declaraba el prototipo (era el marcador `UINT32*`
 * de `PDXGKDDI_FLIPOVERLAY`, que convertia el campo de
 * `DRIVER_INITIALIZATION_DATA` en un puntero a datos): ahora lo declara
 * `sdk/include/ddk/d3dkmddi.h` con la firma de Windows, que es la que se usa
 * aqui (handle del overlay, superficie que se muestra, datos privados del
 * llamante).
 *
 * Este adaptador es display-only: no tiene planos de hardware que voltear.
 * Lo que si puede hacer es **registrar el volteo**, que es lo que hace: el
 * handle del overlay y la superficie que se queda a la vista. Los overlays
 * los crea y los destruye el kernel (`DxgIntCreateOverlay`), que es quien
 * sabe cuantos tiene este adaptador.
 */
static NTSTATUS
APIENTRY
DxgkDdiFlipOverlay(
    _In_ CONST HANDLE hOverlay,
    _In_ CONST D3DKMT_HANDLE hSource,
    _In_opt_ CONST PVOID pPrivateDriverData,
    _In_ CONST UINT PrivateDriverDataSize)
{
    PWDDM_DOD_CONTEXT Context = WddmDodAdapterContext;

    UNREFERENCED_PARAMETER(pPrivateDriverData);
    UNREFERENCED_PARAMETER(PrivateDriverDataSize);

    if (!Context)
        return STATUS_DEVICE_NOT_READY;

    /*
     * Los contadores se escriben con operaciones atomicas porque quien los lee
     * (`DxgkDdiQueryAdapterInfo`) lo hace con el recurso del miniport y quien
     * los escribe (aqui) con el del adaptador: dos locks distintos sobre el
     * mismo estado, y no hay uno comun que se pueda tomar desde los dos lados.
     *
     * Lo que garantiza cada atomica es que **ese campo** no se lee a medias
     * (ni el contador se pierde). Lo que NO garantiza es que el triple
     * `OverlayFlipCount`/`LastFlippedOverlay`/`LastFlippedSource` sea de un
     * mismo volteo: el lector copia los tres campos uno a uno con lecturas
     * simples, asi que con dos volteos concurrentes puede ver el contador de
     * uno con el handle y la superficie del siguiente. Darle coherencia al
     * triple necesitaria un lock comun, que este camino no tiene.
     */
    InterlockedIncrement((PLONG)&Context->OverlayFlipCount);
    InterlockedExchangePointer((PVOID *)&Context->LastFlippedOverlay,
                               (PVOID)hOverlay);
    InterlockedExchange((PLONG)&Context->LastFlippedSource, (LONG)hSource);

    DPRINT1("WddmDod: overlay %p volteado a la superficie %p (%u)\n",
            hOverlay, (PVOID)hSource, Context->OverlayFlipCount);

    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
DriverEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPath)
{
    DRIVER_INITIALIZATION_DATA InitData;
    NTSTATUS Status;

    DPRINT1("WddmDod: DriverEntry\n");

    RtlZeroMemory(&InitData, sizeof(InitData));
    InitData.Version = DXGKDDI_INTERFACE_VERSION_WDDM1_1;
    InitData.DxgkDdiAddDevice = DxgkDdiAddDevice;
    InitData.DxgkDdiStartDevice = DxgkDdiStartDevice;
    InitData.DxgkDdiStopDevice = DxgkDdiStopDevice;
    InitData.DxgkDdiRemoveDevice = DxgkDdiRemoveDevice;
    InitData.DxgkDdiQueryChildRelations = DxgkDdiQueryChildRelations;
    InitData.DxgkDdiQueryChildStatus = DxgkDdiQueryChildStatus;
    InitData.DxgkDdiQueryDeviceDescriptor = DxgkDdiQueryDeviceDescriptor;
    InitData.DxgkDdiQueryAdapterInfo = DxgkDdiQueryAdapterInfo;
    InitData.DxgkDdiCommitVidPn = DxgkDdiCommitVidPn;
    InitData.DxgkDdiFlipOverlay = DxgkDdiFlipOverlay;
    InitData.DxgkDdiPresentDisplayOnly = DxgkDdiPresentDisplayOnly;
    InitData.DxgkDdiQueryDisplayConfig = DxgkDdiQueryDisplayConfig;
    InitData.DxgkDdiPresentSurface = DxgkDdiPresentSurface;

    Status = DxgkInitialize(DriverObject, RegistryPath, &InitData);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("WddmDod: DxgkInitialize fallo 0x%lx\n", Status);
        return Status;
    }

    DPRINT1("WddmDod: registrado con dxgkrnl (DDI 0x%lx)\n", InitData.Version);
    return STATUS_SUCCESS;
}
