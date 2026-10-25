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
} WDDM_DOD_CONTEXT, *PWDDM_DOD_CONTEXT;
