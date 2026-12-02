/*
 * PROJECT:     ReactOS DWM/Milcore
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     El compositor de milcore: la superficie de redireccion y el
 *              handover con dxgkrnl (R4b)
 * COPYRIGHT:   Copyright 2026 ReactOS contributors
 */

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * El compositor de milcore.
 *
 * El compositor (el DWM) es el que **compone** los pixeles: el path de
 * presentacion de dxgkrnl (R4a) entrega al miniport la superficie por
 * referencia, y sin compositor nadie escanea esa superficie.
 *
 * El compositor es **otro proceso**, asi que el frame tiene que ir de un
 * proceso al otro. El mecanismo tiene tres piezas:
 *
 *   - la **superficie de redireccion**: una seccion compartida (con nombre)
 *     que el compositor crea y que el cliente abre por su cuenta. Los
 *     pixeles viven ahi, no en la memoria privada de nadie.
 *   - el **descriptor del handover**: la cabecera de la seccion. La escribe
 *     el cliente antes de presentar (es quien conoce los rectangulos que ha
 *     pedido) y la lee el compositor.
 *   - los **dos eventos**: "hay frame" (lo senala el kernel) y "frame
 *     compuesto" (lo senala el compositor). El kernel los referencia cuando
 *     el compositor se registra, asi que es el kernel quien hace de
 *     intermediario entre los dos procesos.
 */

/* La configuracion del compositor. */
typedef struct _MILCORE_COMPOSITOR_CONFIG
{
    /* El nombre de la seccion compartida: es la superficie de redireccion. */
    LPCWSTR SectionName;
    /* La geometria de la superficie. */
    ULONG Width;
    ULONG Height;
    ULONG BytesPerPixel;
} MILCORE_COMPOSITOR_CONFIG, *PMILCORE_COMPOSITOR_CONFIG;

/*
 * MilCoreCompositor_Start: el compositor crea la superficie de redireccion,
 * los eventos del handover, se registra en el kernel y levanta su hilo.
 *
 * Devuelve TRUE si el compositor esta listo para recibir frames.
 */
BOOL WINAPI
MilCoreCompositor_Start(
    _In_ const MILCORE_COMPOSITOR_CONFIG *Config);

/*
 * MilCoreCompositor_Stop: el compositor se para, se desregistra del kernel y
 * suelta la superficie y los eventos.
 */
VOID WINAPI
MilCoreCompositor_Stop(
    VOID);

BOOL WINAPI
MilCoreCompositor_SetEnabled(
    _In_ BOOL Enabled);

VOID WINAPI
MilCoreCompositor_FailNext(
    VOID);

#ifdef __cplusplus
}
#endif
