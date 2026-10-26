# Roadmap de WDDM completo con GPU

Camino desde el estado actual (display-only, sin GPU) hasta un subsistema
grafico WDDM funcional con GPU real, con la segmentacion, el orden y las
dependencias.

DocumentoGemelo: `ETAPA4.md` contiene el plan **ejecutable** de la Etapa 4
(fases 4.1 a 4.6). Este documento es el camino **de largo plazo** que arranca
donde termina la fase 4.6.

Estado: planificado, nada implementado.

---

## 1. Punto de partida y punto de llegada

**Punto de partida** (tras la fase 4.6 de `ETAPA4.md`):

- `dxgkrnl.sys` existe, carga y se registra (0x600-only).
- Un miniport RDDM display-only se engancha a el y completa el handshake.
- `DxStartupDxgkInt()` conecta win32k con dxgkrnl (CORE-20027 cerrado).
- Las 57 syscalls D3DKMT tienen un proveedor, con statuses honestos.
- La emulacion user-mode de las 60 exports `D3DKMT*` es coherente.

Nota de estado (Fases 4.4 y 4.5, ya cerradas): el punto de partida de este
roadmap tiene **dos** piezas reales mas de las de arriba.

- `DxStartupDxgkInt()` **no** es un stub: win32k pide la tabla de callbacks por
  `IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE`, hace el marshalling user/kernel (el
  provider recibe una copia del request en memoria de kernel) y el provider de
  `dxgkrnl` devuelve un token opaco de adaptador.
- El **contrato de user mode es honesto y completo** (Fase 4.5): las 60
  exports `D3DKMT*` de `gdi32.dll` pasan por una capa de reparto
  (`win32ss/gdi/gdi32_vista/d3dkmtapi.c`) que pregunta al kernel primero y, si
  no hay provider, emula el subconjunto display-only (8 APIs) o responde
  `STATUS_NOT_SUPPORTED` para las 47 que necesitan estado real de GPU. Los
  statuses ya no son ambiguos: `STATUS_NOT_SUPPORTED` ("este sistema no puede
  hacer eso") en vez de `STATUS_PROCEDURE_NOT_FOUND` ("nadie lo implemento").

Lo que **no** hay todavia es el nucleo: las 57 syscalls no tienen todas un
provider real (el provider responde `STATUS_PROCEDURE_NOT_FOUND` en lo que no
implementa, y la capa de user mode lo traduce a `STATUS_NOT_SUPPORTED`), no
hay presentacion, ni fences, ni comandos de GPU, ni compositor. Ver
`ETAPA4.md` (Fases 4.4 y 4.5).

**Punto de llegada**: un juego DirectX 11/12 corre sobre un adaptador real,
con DWM componiendo, sin emulacion de user mode.

---

## 2. La escala del problema, dicha sin adornos

DxgKrnl de Windows real es un kernel grafico completo. Lo que hay que escribir
no son "unas APIs", son cuatro subsistemas coordinados:

1. **Modelo de propiedad**: que proceso posee que salida, cuando, y que pasa
   cuando dos procesos quieren lo mismo.
2. **Gestion de memoria de video**: paginacion, residencia, segmentos,
   prioridades de asignacion.
3. **Planificacion**: un planificador de comandos de GPU con contextos,
   prioridades, preemption y colas.
4. **Sincronizacion y presentacion**: objetos de sincronizacion, fences, flip,
   y el camino de presentacion hacia el compositor de DWM.

Por eso el orden natural es **de dentro hacia fuera**: primero la propiedad y
la memoria, despues la planificacion, al final la GPU. Al reves, el scheduler
no tiene sobre que trabajar.

Estimacion honesta: **meses**, no dias. El display-only es el trampolin;
la GPU real es el proyecto.

---

## 3. Segmentacion

### R0. Display-only con VidPn real (continuacion de la Etapa 4)

Estado de partida: el fallback `DxgkDdiStartDeviceFallback` de 1x1 VidPn.

Trabajo:

- VidPn propio en vez del fallback: `DxgkDdiCreateVidPnSourceOwner`,
  `DxgkDdiSetVidPnSourceOwner`, `DxgkDdiCommitVidPn`,
  `DxgkDdiAcquireFirstPathInfo` / `ReleasePathInfo`.
- `DxgkDdiQueryDisplayConfig` y `DxgkDdiEnumDisplayDevices` devolviendo la
  configuracion real, no un 1x1 sintetico.
- `DxgkDdiSetDisplayMode` y `DxgkDdiCommitVidPn` OverridesNullDesktop` sobre el
  framebuffer de ReactOS.
- Vsync via `DxgkDdiWaitForVerticalBlankEvent` contra el timer real del
  framebuffer.

Salida verificable: el escritorio de ReactOS pasa a drawerse a traves del
camino DxgkKrnl en vez del camino directo de `videoprt`, y el modo de
video se consulta a traves de dxgkrnl.

### R1. Allocations, residency y paging

Trabajo:

- `DxgkDdiCreateAllocation` / `DestroyAllocation` /
  `SetAllocationPriority` / `QueryAllocationResidency`.
- Modelo de segmentos (`DXGK_SEGMENTPREFERENCE`, `DXGK_SEGMENTBANKPREFERENCE`),
  que ya estan en la cabecera `d3dkmddi.h` que se porta en la fase 4.1.
- Paginacion:Traduccion de la direccion de video del allocation a la fisica.
  En el framebuffer esto es trivial (no hay paginacion real); con GPU ya no.
- `DxgkDdiQueryResourceInfo` y `DxgkDdiOpenResource`.

Salida verificable: las allocations del usuario se crean y se destruyen sin
fugas, y `QueryAllocationResidency` responde con verdad.

### R2. Objetos de sincronizacion y fences

Trabajo:

- `DxgkDdiCreateSynchronizationObject` / `DestroySynchronizationObject`.
- `DxgkDdiWaitForSynchronizationObject` / `SignalSynchronizationObject`.
- Integracion con el modelo de objetos del kernel, para poder esperar desde
  user mode con timeout y cancelacion correctos.

Salida verificable: una app puede sincronizar trabajo asincrono a traves de
la ruta de kernel.

### R3. Planificador de GPU

Trabajo:

- Contextos: `DxgkDdiCreateContext` / `DestroyContext` / `Render` /
  `SetContextSchedulingPriority` / `GetContextSchedulingPriority`.
- Colas de hardware (`DxgkDdiCreateHardwareQueue` en el modelo Win8+).
- Preemption y callbacks de scheduler (`DxgkSqmSetSchedulerCallbackState`,
  `DpiSetSchedulerCallbackState`).
- Construccion del comando submission: es la parte que de verdad habla con el
  hardware.

Salida verificable: dos contextos con prioridades distintas compiten por la
GPU de forma determinista.

### R4. Flip y presentacion

Trabajo:

- Modelo de buffers en el path de presentacion, en vez de copia a pantalla.
- `DxgkDdiPresent` / flip / `DxgkDdiFlipOverlay`.
- `DxgkDdiInvalidateActiveVidPn` y `DxgkDdiPollDisplayChildren`.
- Integracion con el compositor de Milcore/DWM, que **ya esta en el arbol**
  (`win32ss/dwm/milcore`, 1294 ficheros) pero nunca ha hablado con dxgkrnl.

Salida verificable: DWM compone frames que provienen de un path de flip real.

### R5. Ownership exclusivo y DWM

Trabajo:

- `DxgkDdDDI` de ownership exclusivo: `CheckExclusiveOwnership`,
  `SetVidPnSourceOwner` con ownership exclusivo, y el bloqueo de salida que
  hoy esta **simulado** con `return FALSE` en
  `win32ss/gdi/ntgdi/d3dkmt.c:36-40`.
- El handover de la pantalla al compositor y de vuelta al escritorio.

Salida verificable: un juego a pantalla completa y DWM alternando ownership
sin artefactos.

### R6. TDR (timeout, detection and recovery)

Trabajo:

- `DxgkSqmSetDword` para configuracion, y las exportaciones TDR del
  `dxgkrnl.spec` (`TdrCreateRecoveryContext`, `TdrResetFromTimeout`,
  `TdrIsRecoveryRequired`, `TdrCompleteRecoveryContext`, ...), hoy todas stub.
- Watchdog de GPU, deteccion de cuelgue, reset del adaptador y reanudacion de
  los contextos.

Salida verificable: un miniport colgado se detecta y el sistema se recupera.

### R7. GPU real

Trabajo:

- Un miniport que hable con una GPU de verdad:PCI, BAR, registros, anillos de
  comandos, heaps de video.
- Busqueda de dispositivo, asignacion de recursos, interrupciones.
- El punto donde el trabajo deja de ser "implementar una API" y pasa a ser
  "escribir un driver de hardware".

Salida verificable: un juego DirectX real corre a la tasa de frames de la
GPU.

---

## 4. Dependencias entre segmentos

```
R0 VidPn display-only
 |
 +--> R1 allocations/paging ----+
 |                              |
 +--> R2 sincronizacion --------+--> R3 scheduler --> R4 flip --> R5 ownership/DWM
                                                     |
                                                     +--> R6 TDR
                                                     +--> R7 GPU real
```

- R1, R2 y R0 son paralelizables entre si.
- R3 necesita R1 (no hay nada que planificar si no hay memoria) y R2 (no hay
  como esperar sin fences).
- R4 necesita R3.
- R5 necesita R4.
- R6 puede empezar en cualquier momento, pero solo se puede **probar** cuando
  hay R3 (un planificador real que puede quedar colgado).
- R7 es el mas caro y el que mas depende del hardware disponible.

---

## 5. Lo que hay que decidir antes de empezar

Estas son preguntas abiertas que conviene resolver **antes** de escribir
codigo, porque las respuestas cambian la arquitectura:

1. **¿Que GPU se usa como referencia?** De esto depende el miniport real. Si
   no hay hardware disponible para desarrollo, R7 no se puede verificar y el
   resto del trabajo no tiene como probarse de punta a punta.
2. **¿Direct3D propio o vkd3d?** El arbol tiene `wined3d` (OpenGL sobre
   GDI) y **si** tiene `vkd3d` (`sdk/lib/vkd3d/`, 27 fuentes), pero como
   **libreria estatica** (`libvkd3d.a`) enlazada dentro de `d3d12.dll` y
   `wined3d.dll`: no hay ningun `vkd3d.dll` que se pueda usar como ICD de
   Vulkan sobre D3D12. El camino mas corto para juegos es:
   - `wined3d` -> GDI/framebuffer: ya funciona, no necesita WDDM.
   - `vkd3d` -> D3D12 -> WDDM: necesita el camino completo de arriba.
   Decision a documentar explicitamente: **WDDM sirve para D3D12 nativo, no
   para wined3d**.
3. **¿El scheduler es por hardware o por software?** Un scheduler por software
   sobre una GPU con colas propias puede ser suficiente para el primer
   milestone real.
4. **¿Que pasa con `win32u.dll`?** Esta pendiente desde antes de la Etapa 4:
   exporta 375 `NtGdi*` pero **nadie lo importa**, y sus stubs usan
   `SyscallId=HEX(1000)` que el kernel no atiende. En NT6.0 real el surface
   `NtGdi` vive en win32u.exe. Decidir si se cablea (moviendo 375 syscalls, con
   radio de impacto enorme) o se deja documentado como no funcional.

---

## 6. Metricas de avance

Para no perder el rumbo, un criterio verificable por segmento:

| Segmento | Metrica |
| --- | --- |
| R0 | El escritorio se dibuja a traves del path de dxgkrnl |
| R1 | `CreateAllocation`/`DestroyAllocation` sin fugas; `QueryAllocationResidency` veraz |
| R2 | Espera con timeout y cancelacion correctas desde user mode |
| R3 | Dos contextos con prioridades distintas compiten de forma determinista |
| R4 | Flip real sin copia intermedia a pantalla |
| R5 | Ownership exclusivo de pantalla handover y devuelta sin artefactos |
| R6 | Un miniport colgado se detecta y se recupera |
| R7 | Un juego DirectX corre a la tasa de frames de la GPU |

En todos los casos, la regresion de `ETAPA4.md` seccion 5 (smoke + 7966 tests /
27 fallos) tiene que seguir verde: un segmento grafico que rompe el escritorio
no esta terminado.

---

## 7. Documentos relacionados

- `ETAPA4.md` — plan ejecutable de la Etapa 4 (lo que se hace ahora)
- `MATRIZ-SOPORTE.md` — desviaciones conocidas (D1..D15)
- `HANDOFF-AI.md` — prompt de traspaso entre sesiones
- `/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md` — plan maestro, Etapa 4 en
  las lineas 94-105
