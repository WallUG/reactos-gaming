#pragma once

#include <ntddk.h>
#include <windef.h>
#include <dispmprt.h>
#include <d3dkmddi.h>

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
