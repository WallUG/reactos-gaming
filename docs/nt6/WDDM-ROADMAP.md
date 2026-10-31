# Roadmap de WDDM completo con GPU

Camino desde el estado actual (display-only, sin GPU) hasta un subsistema
grafico WDDM funcional con GPU, con la segmentacion, el orden, las
dependencias y la piramide de verificacion.

Documento gemelo: `ETAPA4.md` contiene el plan **ejecutable** de la Etapa 4
(fases 4.1 a 4.6). Este documento es el camino **de largo plazo** que arranca
donde termina la fase 4.6.

Estado: **plan cerrado y decisionado** (Fase 4.6 de `ETAPA4.md`, documentacion).
El codigo empieza en la **Fase 5.1 = R0** (VidPn propio), que se describe en
la seccion 7.

Todo lo que este documento afirma del estado actual esta verificado con
comandos sobre el arbol; las referencias `fichero:linea` son la prueba.

---

## 1. Punto de partida verificado

### 1.1 Lo que ya existe (verificado)

| Pieza | Donde | Estado |
| --- | --- | --- |
| `dxgkrnl.sys` (0x600-only) | `drivers/wddm/dxgkrnl/` | Compila, se instala, arranca y se registra |
| Tabla de callbacks del provider | `drivers/wddm/dxgkrnl/wddminterface.c:486-537` | **50 entradas** |
| Callbacks implementados en el provider | el mismo fichero | **9 de 50** (`QueryAdapterInfo`, `ReleaseProcessVidPnSourceOwners`, `CloseAdapter`, `CreateDevice`, `DestroyDevice`, `SetVidPnSourceOwner`, `OpenAdapterFromHdc`, `OpenAdapterFromDeviceName`, `OpenAdapterFromGdiDisplayName`) |
| Callbacks que son stub | `drivers/wddm/dxgkrnl/wddminterface.c:424-464` | **41 de 50** devuelven `STATUS_PROCEDURE_NOT_FOUND` |
| Miniport RDDM display-only | `win32ss/drivers/displays/wddm_dod/wddm_dod.c` | **7** `DxgkDdi*`: `AddDevice`, `RemoveDevice`, `StartDevice`, `StopDevice`, `CommitVidPn`, `PresentDisplayOnly`, `QueryAdapterInfo` |
| VidPn del miniport | `wddm_dod.c:97-129`, `:193-205` | 1 source, 1 target, modo fijo; `CommitVidPn` solo acepta el path 1x1 |
| Contrato de user mode | `win32ss/gdi/gdi32_vista/d3dkmtapi.c` | Las 60 exports `D3DKMT*`: kernel primero, emulacion display-only de reserva (10 APIs emuladas), `STATUS_NOT_SUPPORTED` para las 47 APIs de GPU |
| Enganche de win32k | `win32ss/gdi/ntgdi/d3dkmt.c` | Las 57 syscalls `GdiDdDDI*` con proveedor y marshalling |

### 1.2 Lo que NO existe (verificado)

- **El escritorio no pasa por dxgkrnl.** Nada en `win32ss/` llama a las
  syscalls `D3DKMT*` desde win32k: las unicas llamadas estan en
  `win32ss/gdi/gdi32_vista/d3dkmtapi.c` (user mode). El escritorio sigue por el
  camino clasico de los drivers de display (`win32ss/drivers/displays/vga`,
  `vga_new`, `framebuf`).
- **El path display-only de dxgkrnl no existe.** `DxgkDdiPresentDisplayOnly`
  esta declarado en el miniport (`wddm_dod.c`) y en la cabecera
  (`sdk/include/ddk/dispmprt.h:1776`), pero **nadie lo invoca**: no hay
  scheduler, ni gestor de sources/targets, ni `DxgkDdiCreateVidPnSourceOwner`.
- **El ownership exclusivo es real pero solo del proceso que llama**:
  `NtGdiDdDDICheckExclusiveOwnership` consulta al provider de `dxgkrnl`
  (`win32ss/gdi/ntgdi/d3dkmt.c`), que sabe quien tiene cada fuente en
  exclusiva (E6.12). La comprobacion **entre procesos**
  (`D3DKMTCheckVidPnExclusiveOwnership`) no existe (D63).
- **No hay D3D12 sobre WDDM.** El `vkd3d` del arbol (`sdk/lib/vkd3d/`,
  version 1.x con `libs/vkd3d`, `libs/vkd3d-common`, `libs/vkd3d-shader`) es
  una libreria **estatica** enlazada dentro de `d3d12.dll` y `wined3d.dll`
  (`dll/directx/wine/d3d12/CMakeLists.txt:16`,
  `dll/directx/wine/wined3d/CMakeLists.txt:62`): no hay ningun `vkd3d.dll` ni
  ningun ICD de Vulkan.
- **No hay GPU en la maquina de desarrollo.** El host no expone ninguna GPU
  PCI (se comprueba en `/sys/bus/pci/devices/*/class`: ninguna clase `03`), y
  el arnes arranca en `qemu-system-i386 -M pc` sin `-vga`, o sea con el
  **stdvga** de QEMU.

### 1.3 Punto de llegada

Un juego DirectX 12 corre sobre un adaptador real, con DWM componiendo, sin
emulacion de user mode.

---

## 2. Decisiones tomadas (con su motivo)

| # | Decision | Motivo |
| --- | --- | --- |
| D-1 | **D3D12 viene de `vkd3d-proton` + un ICD de Vulkan que habla con WDDM.** | Es el camino que da D3D12 nativo (lo que piden los juegos) sin escribir un runtime D3D12 desde cero. El `vkd3d` 1.x del arbol no sirve: su API no es la de D3D12 de Windows y va acoplada a una version antigua de Vulkan. |
| D-2 | **R7 se verifica primero con software (lavapipe), no con una GPU fisica.** | El host ya tiene `lvp_icd.json` (lavapipe, rasterizador Vulkan por software) en `/usr/share/vulkan/icd.d/`. Un ICD de Vulkan sobre WDDM hablando con lavapipe permite verificar D3D12 de punta a punta **sin hardware y sin intervencion del operador**. |
| D-3 | **La GPU fisica (GT 710 + adaptador serie) queda como segunda via, para fidelidad de hardware.** | Es la unica forma de medir rates de frames reales, TDR con un hang real y fences con reloj de hardware. Es la via que exige intervencion humana y por eso no es la primera. |
| D-4 | **`win32u.dll` se documenta y no se cablea.** | Exporta 375 `NtGdi*` que nadie importa, con `SyscallId=HEX(1000)` que el kernel no atiende. Mover 375 syscalls tiene un radio de impacto enorme y no aporta nada al camino de WDDM. Queda como desviacion **D17**. |
| D-5 | **El siguiente paso ejecutable es R0 (VidPn propio).** | Es la continuacion natural de la Etapa 4, no depende de GPU y es verificable con el arnés actual. |
| D-6 | **`dxgkrnl` sigue siendo 0x600-only.** | Decidido en la fase 4.1 y confirmado por la 4.5: en 0x502 el driver no existe y la emulacion de user mode cubre el subconjunto display-only. |

---

## 3. La escala del problema, dicha sin adornos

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

Estimacion honesta: **meses**, no dias. El display-only es el trampolin; la
GPU real es el proyecto.

---

## 4. Segmentacion

Cada segmento lleva su estado verificado, el trabajo y una salida que se
puede comprobar con un comando.

### R0. Display-only con VidPn real (continuacion de la Etapa 4)

Estado verificado (Fase 5.1, cerrada): el miniport publica su display real
(640x480x32) con `DxgkDdiQueryDisplayConfig`
(`win32ss/drivers/displays/wddm_dod/wddm_dod.c:272`), valida el commit contra
ese display (`wddm_dod.c:304`) y copia los pixeles al framebuffer en
`DxgkDdiPresentDisplayOnly` (`wddm_dod.c:403`). En dxgkrnl hay un gestor de
VidPn por adaptador (`drivers/wddm/dxgkrnl/dxgvidpn.c`): tomar la propiedad de
una fuente commitea el VidPn y presenta la fuente
(`dxgvidpn.c:169`, `dxgvidpn.c:318`, `dxgvidpn.c:401`). El apitest
`DxgkrnlVidPn` lo comprueba de punta a punta.

Lo que **no** existe todavia, y por que:

- **El escritorio no se dibuja por dxgkrnl, y no se puede todavia.**
  ReactOS no tiene un paso de presentacion del escritorio: GDI escribe directo
  al framebuffer del driver de display (`win32ss/drivers/displays/vga/vgavideo`)
  y no hay superficie de redireccion que llame a `NtGdiDdDDIPresent`. El
  escritorio por la ruta de dxgkrnl pertenece al segmento del compositor
  (R4/R5), no a R0.
- `DxgkDdiEnumDisplayDevices` no existe en el SDK de ReactOS (no hay
  `DXGK_ENUM_DISPLAY_DEVICES`), asi que la lista de monitores sale de
  `DxgkDdiQueryDisplayConfig`.
- `DxgkDdiAcquireFirstPathInfo` / `ReleasePathInfo` y
  `DxgkDdiWaitForVerticalBlankEvent` siguen siendo stub.

Trabajo que queda:

- La integracion con el compositor (R4/R5), que es donde el escritorio
  presentaria por la ruta de dxgkrnl.
- El path WDDM completo (allocations, fences, scheduler) es R1/R2/R3.

Salida verificable: **un cliente de user mode toma la propiedad de una fuente
de un VidPn, dxgkrnl commitea el VidPn y el miniport presenta el contenido de
esa fuente en su framebuffer** (apitest `DxgkrnlVidPn` + evidencia en el log
de serie).

### R1. Allocations, residency y paging

Estado verificado (Fase 5.2, cerrada): `CreateAllocation`, `DestroyAllocation`,
`SetAllocationPriority` y `QueryAllocationResidency` **ya no son stub**. Los
implementa el kernel en `drivers/wddm/dxgkrnl/dxgalloc.c` (no el miniport: el
display-only de este arbol no tiene los DDIs de allocations de la WDDM 1.0, y el
SDK tampoco los declara). `OpenResource` y `QueryResourceInfo` **siguen siendo
stub** (`STATUS_NOT_SUPPORTED`): son el camino del *global share*, que necesita
handles NT reales y una tabla de objetos compartidos entre procesos; es otra
fase.

Lo que hay:

- Dos tablas en el kernel: 64 allocations (handle tokenizado
  `0x0d540000 | indice`) y 16 recursos (`0x0d550000 | indice`), con el proceso
  dueno, el device y el adapter. Un handle que no es de estas tablas es
  `STATUS_INVALID_HANDLE`.
- La **memoria la reserva el kernel** para las allocations que no traen
  memoria del usuario (`NonPagedPool`, tag `dXaM`), con el tamano que dice la
  allocation estandar del tipo `EXISTINGHEAP`; la memoria que trae el usuario no
  se toca nunca.
- La **residency con verdad**: no hay memoria de video en este camino, asi que
  una allocation con memoria esta en la memoria del sistema
  (`RESIDENTINSHAREDMEMORY`) y una que no tiene memoria no esta residente en
  ninguna parte (`NOTRESIDENT`).
- El **destroy del device** se lleva las allocations y los recursos que
  tenian, y el destroy de las allocations se lleva el recurso cuando se queda
  sin ellas. Un fallo a mitad de un create se lleva lo que ya se habia creado.
- La **prioridad** se guarda y se devuelve: en este camino no hay scheduler
  (eso es R3), pero la llamada se acepta y el valor es el que se pidio.

Trabajo que queda (para cuando haya GPU o el scheduler):

- El modelo de segmentos (`DXGK_SEGMENTPREFERENCE`, `DXGK_SEGMENTBANKPREFERENCE`),
  que ya esta en `sdk/include/ddk/d3dkmddi.h`.
- Paginacion: traduccion de la direccion de video del allocation a la fisica.
  En el framebuffer esto es trivial (no hay paginacion real); con GPU ya no.
- `OpenResource` y `QueryResourceInfo`: el global share con handles NT reales.

Salida verificable (cumplida): apitest propio `DxgkrnlAlloc`
(`modules/rostests/apitests/dxgkrnl/DxgkrnlAlloc.c`): **17 checks, 0 fallos**
en 0x600. Cubre crear un recurso con dos allocations (una con la memoria del
test y otra con la que reserva el kernel), la residency de las dos, la
prioridad, el destroy y el uso de un allocation ya destruido
(`STATUS_INVALID_HANDLE`).

### R2. Objetos de sincronizacion y fences

Estado verificado (Fase 5.3, cerrada): `CreateSynchronizationObject`,
`DestroySynchronizationObject`, `WaitForSynchronizationObject` y
`SignalSynchronizationObject` **ya no son stub**. Los implementa el kernel en
`drivers/wddm/dxgkrnl/dxgsync.c` (no el miniport: el display-only de este
arbol no tiene los DDIs de sincronizacion de la WDDM 1.0, y el SDK tampoco los
declara).

Lo que hay:

- Una tabla de 64 objetos con un handle tokenizado (`0x0d530000 | indice`),
  como el del adaptador y el del device, con el proceso dueno y el device que
  lo tiene. Un handle que no es de esta tabla es `STATUS_INVALID_HANDLE` (la
  emulacion de user mode de gdi32 no implementa estos objetos, asi que no hay
  nadie a quien pasarle la llamada).
- Dos tipos de la WDDM 1.0: el **mutex** (binario) y el **semaforo** (con su
  cuenta maxima). Los fences y la notificacion a la CPU son de la WDDM 2.0 y
  responden `STATUS_NOT_SUPPORTED`.
- La espera es **de todos** los objetos (`D3DKMT_WAIT_ALL`): la de cualquiera
  de ellos necesita un evento para todos, que esta implementacion no tiene.
- El plazo se respeta solo con `D3DKMT_WAIT_TIMEOUT` (en unidades de 100ns) y
  es **absoluto**, para que un despertar que no es una señal no alargue la
  espera. `0xffffffffffffffff` es esperar sin plazo.
- La **cancelacion**: al destruir el objeto, o al destruir el device que lo
  tiene, las esperas pendientes se cancelan y el hilo que espera recibe
  `STATUS_CANCELLED`.
- La señal es inmediata: la cuenta sube y los hilos que esperan se despiertan;
  el primero que toma la señal la consume. Una espera de varios objetos es de
  todos o de ninguno: si falla, las señales ya consumidas vuelven a sus
  objetos.

Salida verificable (cumplida): apitest propio `DxgkrnlSync`
(`modules/rostests/apitests/dxgkrnl/DxgkrnlSync.c`): **19 checks, 0 fallos**
en 0x600. Cubre crear, esperar con plazo (expira), senalar, esperar (pasa, con
`SignalCount == 1`), el handle invalido, destruir y la cancelacion (el device
se destruye con una espera pendiente y el hilo recibe `STATUS_CANCELLED`).
Regresion 0x600: **76 suites, 8076 tests, 28 fallos**, `missing=[]`,
`crashed=[]` (el unico fallo sobre la linea base es el flake conocido del SCM
de `LockServiceDatabase`).

Lo que NO hay, y por que:

- **Los fences** (`D3DKMTWaitForSynchronizationObject2` y
  `D3DKMTWaitForSynchronizationObjectFromCpu`) son de la WDDM 2.0 y no estan
  implementados.
- La señal con el modelo de "broadcast" a los context buffers.
- El objeto de espera no sobrevive a la muerte del hilo que espera: cada
  espera usa un evento en la pila del hilo (lo mismo que hace el kernel de
  Windows con su dispatcher, pero aqui el hilo es el dueno del evento).

### R3. Planificador de GPU

Estado verificado: **hecho en la Fase 5.4** (el kernel implementa las seis APIs
en `drivers/wddm/dxgkrnl/dxgsched.c`; antes eran stub). Lo que queda para el
path de hardware:

- Colas de hardware (`DxgkDdiCreateHardwareQueue` en el modelo Win8+): son de
  la WDDM 2.0 y este arbol es WDDM 1.0, con los callbacks de contexto sin
  estructura definida en el SDK.
- Preemption y callbacks de scheduler (`DxgkSqmSetSchedulerCallbackState`,
  `DpiSetSchedulerCallbackState`).
- Construccion del comando submission: es la parte que de verdad habla con el
  hardware (el buffer de comandos y su ejecucion).

Lo que si hace el kernel ahora: contextos con dueno (proceso y device), las
seis APIs de contexto y render, la prioridad con las clases del SDK
(`D3DKMT_SCHEDULINGPRIORITYCLASS`), un dueno de la GPU por adaptador con
preempcion por prioridad, el drain de `D3DKMTWaitForIdle` y la salida
observable en `D3DKMT_RENDER.QueuedBufferCount`.

Salida verificable: **cumplida** — dos contextos con prioridades distintas
compiten por la GPU de forma determinista (apitest `DxgkrnlSched`: 33 checks,
0 fallos).

### R4. Flip y presentacion

Estado verificado: `Present`, `InvalidateActiveVidPn`, `PollDisplayChildren`,
`FlipOverlay` y `GetPresentHistory` son stub; el compositor existe
(`win32ss/dwm/milcore`) pero nunca ha hablado con dxgkrnl.

Trabajo:

- Modelo de buffers en el path de presentacion, en vez de copia a pantalla.
- `DxgkDdiPresent` / flip / `DxgkDdiFlipOverlay`.
- Integracion con el compositor de Milcore/DWM.

Salida verificable: DWM compone frames que provienen de un path de flip real.

### R5. Ownership exclusivo y DWM

Estado verificado (E6.12, cerrada): `NtGdiDdDDICheckExclusiveOwnership`
consulta al provider de `dxgkrnl`, que sabe quien tiene cada fuente en
exclusiva; `SetVidPnSourceOwner` toma la propiedad en exclusiva en el camino
real y tambien en el emulado de user mode; el compositor (el DWM) cede la
fuente en exclusiva cuando un cliente la pide y la recupera cuando el cliente
la suelta, con los dos avisos (`ScreenLost` y `ScreenGained`). La suite
`DxgkrnlOwnership` (27 checks, 0 fallos) lo comprueba con dos procesos.

Trabajo:

- Ownership exclusivo de verdad: `CheckExclusiveOwnership` consultando el
  estado real, y `SetVidPnSourceOwner` PUEDE tomar la propiedad. **Hecho**
  (E6.12).
- El handover de la pantalla al compositor y de vuelta al escritorio.
  **Hecho** (E6.12): el kernel media la cesion (D59).
- Queda la comprobacion **entre procesos** (`D3DKMTCheckVidPnExclusiveOwnership`),
  que necesita un syscall con parametros que este arbol no tiene (D63).

Salida verificable: un juego a pantalla completa y DWM alternando ownership sin
artefactos. La alternancia se puede ver ya con la suite `DxgkrnlOwnership` (el
cliente toma, suelta y vuelve a tomar, y el compositor cuenta los dos
avisos), pero sin el escritorio de verdad (D56) todavia no hay un juego que
alterne con el DWM.

### R6. TDR (timeout, detection and recovery)

Estado verificado: las exportaciones TDR del `dxgkrnl.spec`
(`TdrCreateRecoveryContext`, `TdrResetFromTimeout`,
`TdrIsRecoveryRequired`, `TdrCompleteRecoveryContext`, ...) son todas stub, y
`DxgkSqmSetDword` no esta implementado.

Trabajo:

- Watchdog de GPU, deteccion de cuelgue, reset del adaptador y reanudacion de
  los contextos.
- Las exportaciones TDR y `DxgkSqmSetDword`.

Salida verificable: un miniport colgado se detecta y el sistema se recupera.

### R7. GPU real (y D3D12 encima)

Estado verificado: no hay GPU en la maquina de desarrollo; el host si tiene
ICD de Vulkan de software (`lvp_icd.json`, lavapipe) y tambien los de
nouveau, radeon, intel, virtio, asahi y gfxstream.

Trabajo (en este orden):

1. **El ICD de Vulkan sobre WDDM** (D-1): un driver de Vulkan que expondrá los
   comandos de WDDM como una cola de Vulkan. Es el trabajo grande de este
   segmento y no necesita GPU.
2. **D3D12 encima**: `vkd3d-proton` (D3D12 -> Vulkan) construido contra ese
   ICD.
3. **El miniport real**: PCI, BAR, registros, anillos de comandos, heaps de
   video, interrupciones.
4. **La via fisica** (D-3): la misma interfaz probada contra una GPU real
   (GT 710 con adaptador serie) para medir rates de frames, fences con reloj de
   hardware y TDR con un hang real.

Salida verificable: un juego DirectX 12 corre a la tasa de frames de la GPU
(con lavapipe: la misma tuberia, con rates de software).

---

## 5. Dependencias entre segmentos

```
R0 VidPn display-only
 |
 +--> R1 allocations/paging ----+
 |                              |
 +--> R2 sincronizacion --------+--> R3 scheduler --> R4 flip --> R5 ownership/DWM
                                                      |
                                                      +--> R6 TDR
                                                      +--> R7 GPU real (ICD Vulkan + vkd3d-proton)
```

- R1, R2 y R0 son paralelizables entre si.
- R3 necesita R1 (no hay nada que planificar si no hay memoria) y R2 (no hay
  como esperar sin fences).
- R4 necesita R3.
- R5 necesita R4.
- R6 puede empezar en cualquier momento, pero solo se puede **probar** cuando
  hay R3 (un planificador real que puede quedar colgado).
- R7 no necesita GPU fisica para su parte de ICD de Vulkan + D3D12: se
  verifica con lavapipe (D-2). La parte de miniport real si la necesita (D-3).

---

## 6. La piramide de verificacion

Cada capa se puede comprobar sin la de arriba, y cada una mas abajo es mas
caracteristica del hardware real:

| Capa | Que se verifica | Como |
| --- | --- | --- |
| V1 · Arnes en QEMU | El escritorio no se rompe, las syscalls no cuelgan, los status son los esperados | `tools/nt6/regtest.py` y `tools/nt6/smoke.py` (stdvga de QEMU) |
| V2 · Framebuffer de ReactOS | VidPn, presentacion y modo de video por el path DxgkKrnl | Un cliente de user mode toma la propiedad de una fuente, el kernel commitea el VidPn y el miniport presenta el contenido en su framebuffer (apitest `DxgkrnlVidPn` + log de serie). El **escritorio** dibujandose por dxgkrnl no es de R0: no hay compositor (es R4/R5) |
| V3 · Vulkan por software | D3D12 completo (vkd3d-proton) sobre WDDM, sin hardware | El ICD de Vulkan de WDDM sobre `lvp_icd.json` (lavapipe) |
| V4 · GPU fisica | Rates, fences con reloj de hardware, TDR real | GT 710 + adaptador serie (D-3) |

Regla: **ningun segmento se da por terminado con una capa superior sin
haberlo probado en la inferior**.

---

## 7. Fase 5.1 (R0): el siguiente paso ejecutable

> **Estado: cerrada (verificada con comando).** Esta seccion es el plan tal y
> como se ejecuto; al final esta el resultado y lo que quedo fuera.

### 7.1 Que habia que hacer

T1. **El path display-only en dxgkrnl**: un gestor de sources y targets por
   adaptador (la tabla que ya existe para los dispositivos en
   `wddminterface.c:52-59` sirve de patron), con los callbacks del miniport
   `DxgkDdiCreateVidPnSourceOwner`, `DxgkDdiSetVidPnSourceOwner` (tomar la
   propiedad ya no responde `STATUS_NOT_SUPPORTED`: E6.12 lo hace en el kernel
   y en la emulacion de user mode) y `DxgkDdiDestroyVidPnSourceOwner`.

T2. **`CommitVidPn` de verdad**: el provider pasa al miniport la
   configuracion del VidPn (targets, modos, paths) y el miniport la acepta si
   corresponde con su framebuffer, en vez de aceptar solo el 1x1.

T3. **La presentacion**: dxgkrnl llama a `DxgkDdiPresentDisplayOnly` con el
   callback de progreso, y el miniport copia al framebuffer. El kernel necesita
   el equivalente de `DxgIntPresent` (hoy stub) y el camino de rebote de
   punteros.

T4. **win32k presenta por la ruta nueva**: la superficie de redireccion del
   escritorio llama a `NtGdiDdDDIPresent` con el handle de adaptador que
   devuelve `D3DKMTOpenAdapterFromHdc`.

T5. **La configuracion real**: `DxgkDdiQueryDisplayConfig` y
   `DxgkDdiEnumDisplayDevices` en el miniport, leyendo el modo y la
   resolucion del framebuffer.

T6. **El test propio**: un apitest que compruebe que el path nuevo responde
   (adaptador, VidPn, presentacion) y que el escritorio sigue vivo.

### 7.2 Criterios de aceptacion

1. `ninja` termina sin errores en las cuatro configuraciones.
2. El apitest propio de la fase da **0 fallos** en 0x600.
3. Regresion 0x600: **>= 74 suites, >= 8030 tests, 27 fallos estables**
   (mas los condicionales documentados: `SetConsoleWindowInfo` +10,
   `LockServiceDatabase` +1), `missing=[]`, `crashed=[]`.
4. Regresion 0x502: **70 suites, >= 7796 tests, 27 fallos estables** (mas los
   condicionales), `missing=[]`, `crashed=[]` (el driver no existe en 5.2: el
   camino nuevo no debe cambiar esa linea).
5. Smoke 0x600 y 0x502: `passed: true`.
6. En el log de serie aparece la presentacion por el path nuevo (no solo la
   copia directa al framebuffer).

### 7.3 Puertas de verificacion

Las mismas de `ETAPA4.md` seccion 5 (`smoke.py`, `regtest.py` con
`--two-stages`, el test propio del PR, y `git status`/`git diff` revisados
antes de commitear). La puerta especifica de esta fase es la **6**: sin la
evidencia en el log de serie, la fase no esta terminada.

### 7.4 Riesgos de la fase

- T4 toca el camino de presentacion del escritorio: es el punto donde un error
  se ve como "pantalla negra". La puerta es el smoke mas la regresion, y el
  log de serie.
- T1/T2 dependen del contrato exacto de `D3DKMT_SETVIDPNSOURCEOWNER` (que
  ya se usa en la 4.5) y de los structs de VidPn de `d3dkmddi.h`, que hay que
  leer antes de escribir el codigo.

### 7.5 Lo que se hizo de verdad

El plan original se corrigio con el codigo delante, en dos puntos:

- **T1 se hizo con los DDIs que existen en Windows.** El plan hablaba de
  `DxgkDdiCreateVidPnSourceOwner` y `DxgkDdiDestroyVidPnSourceOwner`; esos
  callbacks **no existen** en el contrato de WDDM (la propiedad se toma con
  `SetVidPnSourceOwner` y se suelta con `ReleaseProcessVidPnSourceOwners`).
  Lo que se implemento es el gestor de VidPn por adaptador
  (`drivers/wddm/dxgkrnl/dxgvidpn.c`, nuevo): sources, targets, paths,
  `DxgIntVidPnSetSourceOwner` (toma la propiedad, commitea y presenta),
  `DxgIntVidPnCommit`, `DxgIntVidPnPresent` y
  `DxgIntVidPnReleaseProcessSourceOwners`.
- **T4 se quedo fuera, con motivo.** ReactOS no tiene compositor ni paso de
  presentacion del escritorio (GDI escribe directo al framebuffer del driver
  de display), asi que no hay ninguna superficie de redireccion que pueda
  llamar a `NtGdiDdDDIPresent`. Ponerlo ahi seria inventar un camino que
  Windows no tiene. La presentacion por el path nuevo la dispara el propio
  kernel tras un commit correcto, que es lo que se puede verificar hoy; la
  integracion con el compositor es trabajo de R4/R5.

Lo demas salio como estaba planeado:

- **T2**: el contrato del VidPn es `DXGK_VIDPN_CONFIG` (extension de ReactOS
  en `sdk/include/ddk/d3dkmddi.h`), que viaja en `DXGKARG_COMMITVIDPN`. El
  miniport valida que el target, el modo y los paths correspondan con su
  display, y rechaza el commit con `STATUS_UNSUCCESSFUL` si no cuadran.
- **T3**: la presentacion va por `DxgkDdiPresentDisplayOnly` con su callback de
  progreso (`DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_COMPLETE`); el miniport copia
  los pixeles al framebuffer y calcula un checksum. El framebuffer se pide
  perezoso (solo en la primera presentacion) y se libera en `RemoveDevice`.
- **T5**: `DxgkDdiQueryDisplayConfig` (extension de ReactOS) publica el
  display del miniport: 640x480x32, 1 source, 1 target y 1 path.
  `DxgkDdiEnumDisplayDevices` no se implemento porque **no existe en el SDK de
  ReactOS** (no hay `DXGK_ENUM_DISPLAY_DEVICES`): la lista de monitores sale
  de la config.
- **T6**: `modules/rostests/apitests/dxgkrnl/DxgkrnlVidPn.c`: abre el
  adaptador, crea el device, toma la propiedad de la fuente 0, comprueba que
  el miniport commiteo y presento (contadores, bytes copiados, checksum del
  framebuffer, modo publicado), suelta la propiedad, y comprueba los errores
  (source inexistente -> `STATUS_INVALID_PARAMETER`, device invalido ->
  `STATUS_INVALID_HANDLE`).

El estado del VidPn de un adaptador **lo comparten varios procesos** (el que
toma la propiedad de la fuente, el que presenta y el que cierra el adaptador),
asi que se serializa con un `ERESOURCE` por adaptador. La toma del recurso
sube a `APC_LEVEL` y bloquea las APCs de kernel: el `ERESOURCE` de ReactOS
avisa (y entra en el depurador, con lo que la regresion se queda colgada) si
se toma por debajo de `APC_LEVEL`.

El miniport tambien se dejo con las validaciones que le tocan: el `Pitch` de
la fuente se comprueba antes de leerla, el rect se recorta contra el
framebuffer (y no solo contra la fuente), el commit rechaza un source que no
quepa en el display, y el progreso de la presentacion se avisa **tambien cuando
falla** (el kernel se queda esperando si el miniport devuelve un error sin
avisar).

Ademas se corrigieron dos **fallos de fondo** que hacian que nada de esto
funcionara:

1. `displib` hacia
   `(PDRIVER_INITIALIZATION_DATA)KmdDodInitializationData`, un cast entre dos
   structs con layouts distintos, asi que `DxgkDdiCommitVidPn` y
   `DxgkDdiPresentDisplayOnly` se leian en offsets equivocados. Ahora
   `DxgkInitializeDisplayOnlyDriver` mapea campo a campo
   (`sdk/lib/drivers/rddm/displib/Dxgk.c`).
2. El marshalling de win32k **no copiaba de vuelta** el resultado de los
   syscalls que lo devuelven en el struct (`D3DKMTCreateDevice` entre otros):
   el macro `DXG_FORWARD_IN` copia la peticion, llama al provider y **se
   queda con el resultado**, asi que `D3DKMTCreateDevice` devolvia un device
   handle vacio y todo lo de despues fallaba con `STATUS_INVALID_HANDLE`. Los
   syscalls cuyo struct tiene campos de salida pasan a `DXG_FORWARD_INOUT`
   (`win32ss/gdi/ntgdi/d3dkmt.c`); los que son `_In_ const` en su prototipo se
   quedan con `IN`, porque `ProbeForWrite` **escribe** en la pagina en
   ReactOS y un llamante con un buffer de solo lectura pasaria a recibir
   `STATUS_ACCESS_VIOLATION`.

### 7.6 Resultado verificado

| Criterio | Resultado |
| --- | --- |
| 1. Compila 0x600, 0x502 y los dos smokes | Correcto |
| 2. Apitest `DxgkrnlVidPn` | 0 fallos en 0x600 |
| 3. Regresion 0x600 | 75 suites, 8057 tests, 27 fallos, `missing=[]`, `crashed=[]` |
| 4. Regresion 0x502 | 70 suites, 7796 tests, 27 fallos estables (en la corrida, +1 condicional de `LockServiceDatabase`) |
| 5. Smokes 0x600 y 0x502 | `passed: true` |
| 6. Log de serie | `WddmDod: commit 1 aceptado`, `WddmDod: presentacion 1: ...`, `DxgKrnl: la presentacion del source 0 termino con 0` |

La suite nueva solo corre en 0x600: el miniport no esta en la imagen de 5.2
(la linea de 5.2 no cambia).

---

## 8. Metricas de avance

| Segmento | Metrica | Como se comprueba |
| --- | --- | --- |
| R0 | Un cliente toma la propiedad de una fuente, el kernel commitea el VidPn y el miniport presenta el contenido en su framebuffer | Apitest propio `DxgkrnlVidPn` + evidencia en el log de serie |
| R1 | `CreateAllocation`/`DestroyAllocation` sin fugas; `QueryAllocationResidency` veraz | Apitest propio con conteo de fugas |
| R2 | Espera con timeout y cancelacion correctas desde user mode | Apitest propio con espera y cancelacion |
| R3 | Dos contextos con prioridades distintas compiten de forma determinista | Apitest propio con dos contextos |
| R4 | Flip real sin copia intermedia a pantalla | Evidencia en el log + captura del escritorio |
| R5 | Ownership exclusivo de pantalla, handover y devuelta sin artefactos | Apitest propio + pruebas de alternancia |
| R6 | Un miniport colgado se detecta y se recupera | Miniport de prueba que se cuelgue a proposito |
| R7 | Un juego D3D12 corre sobre WDDM | vkd3d-proton + un test de D3D12 sobre el ICD propio |

En todos los casos, la regresion de `ETAPA4.md` seccion 5 tiene que seguir
verde: un segmento grafico que rompe el escritorio no esta terminado. La
referencia actual es **8030 tests / 27 fallos** en 0x600 y **7796 tests / 27
fallos** en 0x502 (mas los fallos condicionales que dependen del entorno:
`SetConsoleWindowInfo` y `LockServiceDatabase`). Con la Fase 5.1 la linea de
0x600 tiene una suite mas (`DxgkrnlVidPn`, 27 checks) y la de 0x502 no cambia:
el miniport display-only no esta en la imagen de 5.2.

---

## 9. Riesgos transversales

- **El orden importa**: un scheduler sin memoria que planificar (R3 antes de
  R1) o sin fences (R3 antes de R2) es trabajo que hay que deshacer.
- **El radio de impacto de la superficie de user mode**: cambiar el camino de
  presentacion toca `win32k`, `gdi32`, `dxgkrnl` y el miniport a la vez. Por
  eso la fase 4.5 dejo el contrato de user mode aislado en una capa
  (`d3dkmtapi.c`): tocar la presentacion no obliga a tocar el reparto.
- **El coste real esta en el scheduler y en la presentacion**, no en las
  APIs: la mayoria de los callbacks ya tienen su sitio en las tablas; lo que
  falta es la logica que los coordina.
- **La GPU fisica no esta aqui**: todo lo que se pueda verificar con lavapipe
  (D-2) se verifica con lavapipe, y la via fisica (D-3) queda para lo que de
  verdad necesita hardware (rates, TDR, fences de hardware).

---

## 10. Documentos relacionados

- `ETAPA4.md` — plan ejecutable de la Etapa 4 (fases 4.1 a 4.6)
- `MATRIZ-SOPORTE.md` — desviaciones conocidas (D1..D17)
- `HANDOFF-AI.md` — prompt de traspaso entre sesiones
- `BASELINE-TESTS.md` — linea base de la regresion
- `/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md` — plan maestro, Etapa 4 en
  las lineas 94-105
