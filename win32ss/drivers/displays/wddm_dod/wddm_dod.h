#pragma once

#include <ntddk.h>
#include <windef.h>
#include <dispmprt.h>
#include <d3dkmddi.h>

/*
 * La identidad del adaptador (E6.27): lo que `D3DKMTOpenAdapter` entrega al
 * que abre el adaptador. El adaptador del miniport es el de la GT 710
 * (GK208B): vendor 0x10DE, device 0x128B del INF de NVIDIA
 * (`nv_dispi.inf`: `PCI\VEN_10DE&DEV_128B` = "NVIDIA GeForce GT 710").
 *
 * Los BAR son los tres huecos de registros que el driver de NVIDIA usa
 * (`RMVGPUGpInBAR0`, `RMBar1ApertureSizeMB`, `RMBar2ApertureSizeMB` en el
 * propio `nvlddmkm.sys`, verificado con `strings`): BAR0 los registros,
 * BAR1/BAR2 los aperturas. Se publican con base y tamano porque el tamano
 * es lo que dice si el hueco cabe.
 *
 * El origen de los valores se publica tambien (`Source`): en la maquina con
 * la GPU se leen del PCI config del dispositivo; en una maquina sin GPU
 * NVIDIA (el arnes de QEMU) se usa el modelo declarado aqui. Lo segundo es
 * una desviacion, y por eso se declara y no se deduce.
 */
#define WDDM_DOD_ADAPTER_SIGNATURE 0x4d414457 /* 'WdAM' */

/* De donde salen los datos de la identidad. */
#define WDDM_DOD_ADAPTER_SOURCE_MODEL 0 /* el modelo declarado aqui */
#define WDDM_DOD_ADAPTER_SOURCE_PCI   1 /* leido del PCI config 0x10DE */

typedef struct _WDDM_DOD_ADAPTER_BAR
{
    ULONG_PTR BaseAddress; /* La direccion base del hueco (0 si no existe) */
    ULONG Size;            /* El tamano en bytes (0 si no existe) */
} WDDM_DOD_ADAPTER_BAR, *PWDDM_DOD_ADAPTER_BAR;

typedef struct _WDDM_DOD_ADAPTER_IDENTITY
{
    ULONG Signature;
    ULONG Size;
    USHORT VendorId;  /* 0x10DE */
    USHORT DeviceId;  /* 0x128B = GT 710 (GK208B) */
    UCHAR RevisionId; /* 0xA1 */
    USHORT SubSystemId;
    USHORT SubVendorId;
    UCHAR BaseClass;  /* 0x03 = display */
    UCHAR SubClass;
    /* La version de DDI que anuncio el miniport al registrarse (WDDM 1.1
       = 0x1010). La negociada es la misma en este camino: dxgkrnl acepta
       WDDM 1.0 y posteriores, y la pareja completa queda en el log. */
    ULONG DdiVersion;
    ULONG Source; /* WDDM_DOD_ADAPTER_SOURCE_* */
    WDDM_DOD_ADAPTER_BAR Bar0;
    WDDM_DOD_ADAPTER_BAR Bar1;
    WDDM_DOD_ADAPTER_BAR Bar2;
    WDDM_DOD_ADAPTER_BAR Bar3;
    /*
     * Los volteos de overlay que el miniport ha registrado (el volteo no
     * tiene plano de hardware en este camino, ver wddm_dod.c): con los dos
     * ultimos valores se puede comprobar cual se volteo y a que superficie.
     *
     * Los escribe `DxgkDdiFlipOverlay` con operaciones atomicas y los lee
     * `DxgkDdiQueryAdapterInfo` con el recurso del miniport: quien escribe
     * llega con el recurso del adaptador, que es otro lock, asi que las
     * escrituras tienen que ser atomicas para que un lector no vea un campo a
     * medio escribir. El triple entero (contador, handle y superficie) no es
     * coherente entre si con dos volteos concurrentes: darselo necesitaria un
     * lock comun, que este camino no tiene (ver wddm_dod.c).
     */
    ULONG OverlayFlipCount;
    ULONG_PTR LastFlippedOverlay;
    ULONG LastFlippedSource;
} WDDM_DOD_ADAPTER_IDENTITY, *PWDDM_DOD_ADAPTER_IDENTITY;

/*
 * Miniport RDDM display-only: un adaptador, un VidPn source y un VidPn target.
 * El contexto del miniport es el propio objeto de dispositivo fisico que le
 * pasa dxgkrnl, mas los contadores de la presentacion.
 */
typedef struct _WDDM_DOD_CONTEXT
{
    PDEVICE_OBJECT PhysicalDeviceObject;
    ULONG PresentCount;
    ULONG CommitVidPnCount;
    BOOLEAN Started;

    /*
     * Fase 5.1 (R0): el miniport tiene un display propio, con su framebuffer
     * en memoria de kernel. La presentacion copia los pixeles ahi, asi que la
     * copia es real y su resultado se puede comprobar con la suma de
     * comprobacion.
     */
    PVOID FrameBuffer;
    ULONG FrameBufferSize;
    ULONG FrameBufferWidth;
    ULONG FrameBufferHeight;
    ULONG FrameBufferBpp;
    ULONG FrameBufferChecksum;
    ULONG PresentBytes;
    ULONG PresentFailures;

    /* La configuracion del display que el miniport publica. */
    DXGK_VIDPN_CONFIG VidPnConfig;

    /* La ultima configuracion que dxgkrnl commiteo y el miniport acepto. */
    DXGK_VIDPN_CONFIG CommittedVidPnConfig;

    /* El propietario de la fuente, que dxgkrnl entrega con el commit. */
    ULONG SourceOwnerCount;
    ULONG LastSourceId;

    /*
     * Fase 5.2 (R4a): la presentacion con modelo de buffers. La superficie
     * se entrega por referencia y el miniport la registra: no se copia a la
     * pantalla, porque la superficie es memoria del usuario y escanearla en
     * modo kernel seria un fallo. Lo que se registra es lo que permite
     * observar la llamada de presentacion desde user mode.
     */
    ULONG PresentSurfaceCount;
    ULONG_PTR LastSurface;
    ULONG LastSurfaceWidth;
    ULONG LastSurfaceHeight;
    ULONG LastSurfaceBytesPerPixel;
    LONG LastSurfacePitch;
    RECT LastSourceRect;
    RECT LastTargetRect;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID LastPresentSourceId;

    /*
     * El adaptador (E6.27): su identidad es lo que `D3DKMTOpenAdapter` da a
     * conocer al que lo abre. Se rellena en StartDevice, una sola vez: si el
     * PDO no da GPU NVIDIA en el bus PCI, la identidad es el modelo.
     */
    WDDM_DOD_ADAPTER_IDENTITY AdapterIdentity;

    /*
     * El hijo del adaptador (E6.27, `QueryDeviceInfo`): un display-only con
     * un target tiene un hijo de tipo display, que es el monitor. Su
     * descriptor es el que `DxgkDdiQueryDeviceDescriptor` entrega.
     */
    DXGK_CHILD_DESCRIPTOR Child;

    /*
     * Los overlays (E6.27, `FlipOverlay`): el adaptador es display-only, no
     * tiene planos de hardware que voltear. Los overlays los crea y los
     * destruye el kernel; el miniport registra los volteos, que es lo que se
     * puede observar sin hardware.
     */
    ULONG OverlayFlipCount;
    ULONG_PTR LastFlippedOverlay;
    ULONG LastFlippedSource;
} WDDM_DOD_CONTEXT, *PWDDM_DOD_CONTEXT;

/*
 * Los datos privados del miniport: la via por la que un programa de usuario
 * puede preguntar al miniport como va. La estructura se declara aqui y en el
 * api test, que no puede incluir las cabeceras del kernel.
 */
#define WDDM_DOD_PRIVATE_DATA_SIGNATURE 0x4d446457 /* 'WdDM' */

typedef struct _WDDM_DOD_PRIVATE_DATA
{
    ULONG Signature;
    ULONG Size;
    ULONG CommitVidPnCount;
    ULONG PresentCount;
    ULONG PresentBytes;
    ULONG PresentFailures;
    ULONG FrameBufferChecksum;
    ULONG FrameBufferWidth;
    ULONG FrameBufferHeight;
    ULONG FrameBufferBpp;
    ULONG SourceOwnerCount;
    ULONG LastSourceId;
    /* La presentacion con modelo de buffers (R4a). */
    ULONG PresentSurfaceCount;
    ULONG_PTR LastSurface;
    ULONG LastSurfaceWidth;
    ULONG LastSurfaceHeight;
    ULONG LastSurfaceBytesPerPixel;
    LONG LastSurfacePitch;
    RECT LastSourceRect;
    RECT LastTargetRect;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID LastPresentSourceId;
} WDDM_DOD_PRIVATE_DATA, *PWDDM_DOD_PRIVATE_DATA;
