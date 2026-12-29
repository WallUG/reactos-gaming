# Primer arranque de amd64 en el PC real

## Alcance

El 2026-12-29 la ISO i386 funciono entera en el PC real (H81, GT 710, teclado
USB compuesto). La de amd64 llego al escritorio con la VGA a 640x480 y 16
colores, y con el depurador parado por un assert de USB. Son dos fallos propios
de amd64: usa el dxgkrnl y el HID de LiberNT, e i386 no. Al arreglarlos salio un
tercero, con mas de 4 GB de memoria.

La segunda ISO ya arrancaba el driver de NVIDIA y se paraba con 0xB4. La tercera
llego al escritorio con el monitor sin senal. Las dos cosas estan en
[GT 710](#gt-710). **La cuarta se ve bien**: ese mismo dia, por BIOS, 1366x768.

## Pantalla

El driver de NVIDIA se carga por `CriticalDeviceDatabase` antes de instalarse.
Todavia no hay clave de software, y `DxgkpAddDevice` lo daba por error
(0xC0000034). Tampoco habia otro adaptador WDDM que diera el escritorio, y
quedaba `VgaSave`. En LiberNT lo da `BasicDisplay` hasta que la GPU arranca, y
quien lleva el dibujo de GDI a la pantalla es `cdd.dll`. Faltaban los dos.

| Que faltaba | Donde |
|---|---|
| Sin clave de software, usar la del servicio | `dxgkrnl/adapter.c` |
| UMD e ICD de NVIDIA en la clave del servicio | `hivesys-nvlddmkm-amd64.inf` |
| `BasicDisplay` en el registro de la ISO | `drivers/directx/CMakeLists.txt` |
| `cdd.dll`, portado de LiberNT | `win32ss/drivers/displays/cdd/` |
| `ExGetFirmwareType`, para pedir el modo a la BIOS | `ntoskrnl/nt10/` |
| Quitar la pantalla a la imagen de arranque | `softgpu/platform_root.c` |
| Devolver el bufer de la BIOS (se perdia siempre) | `hal/.../x86bios.c` |
| `cdd` por delante de `framebuf` | `win32ss/gdi/eng/ldevobj.c` |
| Vaciar el dibujo pendiente cada 10 ms | `ntgdi/gdibatch.c`, `input.c` |

`cdd` va sin lo que solo usa el compositor (DWM) de LiberNT, que aqui no hay. No
importa nada de `ntoskrnl`: el cargador rechaza un driver de GDI que lo haga.

Los cambios de win32k estan dentro de `NT6_WDDM_LIBERNT`. La i386, que usa
`drivers/wddm/dxgkrnl` y el cdd interno de win32k, no los compila.

## GT 710

El driver 365.19 es WDDM 1.3. En ese PC, LiberNT usa otro mas nuevo, que se
maneja de otra forma, y su dxgkrnl no tenia probado este camino. La referencia es
`drivers/wddm/dxgkrnl`, el que ya encendia el monitor.

| Que pasaba | Que se hace ahora |
|---|---|
| Paginacion por el nodo 0, sin respuesta: 0xB4 | nodo de `PagingNode` (el 6) y contextos de los anteriores |
| Apertura configurada por la GPU | se configura en `BuildPagingBuffer`, sin bufer |
| Datos privados del bufer liberados antes de tiempo | viven tanto como el bufer |
| Sin pantalla a la que volver si la GPU falla en UEFI | `InbvGetGop...` describe la del firmware |
| Por UEFI, el escritorio de `BasicDisplay` no se ve | win32k le quita la pantalla al arranque |
| `CommitVidPn` sin primaria: exito y monitor sin senal | la primaria del modo nuevo se crea antes |
| El mismo flip en cada refresco | solo cuando cambia la superficie |
| v-sync pedido con la salida apagada | se vuelve a pedir tras el commit |

`modules/rostests/drivers/wddm13` imita ese contrato sobre la VGA de QEMU y dice
VIOLATION cuando algo no encaja. Entra en la imagen con
`-DNT6_WDDM13_TEST=ON`. **Nunca en una ISO para el PC real.**

## USB

El `hidusb` de LiberNT pregunta con un IOCTL propio si una interfaz es la del
teclado del depurador. `usbccgp` se paraba con `ASSERT(FALSE)` ante cualquier
IOCTL que no conociera, y solo pasa con dispositivos compuestos. Ahora avisa y
responde `STATUS_NOT_IMPLEMENTED`, que es lo que `hidusb` espera de un padre que
no lo admite.

## Memoria por encima de 4 GB

Salio al repetir las pruebas con 5,5 GB en QEMU; el PC real tiene 8. Un
controlador que solo direcciona 32 bits usa bufers intermedios del HAL, uno por
pagina. Al terminar una lectura, `HalPutScatterGatherList` copiaba todos los
trozos desde el primer bufer, e `IoFlushAdapterBuffers` decidia si copiar mirando
solo la primera pagina. El sistema leia del CD codigo que no era: cada arranque
se paraba en un sitio (0xFC, 0xC0000139, un assert de win32k).

`HalPutScatterGatherList` avanza ahora de bufer con cada trozo, y la copia se
decide pagina a pagina (`hal/halx86/generic/dma.c`). LiberNT tiene arreglado lo
primero y no lo segundo, que afecta a USB. De LiberNT viene tambien no pasarse
del final de la tabla de bufers al ampliarla.

En i386 no hay memoria ahi arriba y ese camino no se usa. Arrancando de un
pendrive tampoco se notaba al cargar el sistema, que ya esta en memoria, pero si
con un disco en modo IDE o una memoria USB.

## Red y sonido

La ISO de amd64 llevaba los drivers Realtek de i386, que no cargan (0xC0000130).
Ya no van. La red la lleva `basicnet`, cuyo INF incluye la 10EC:8136. **Sonido no
hay**: falta un driver de HD Audio de 64 bits.

## Pruebas

| Prueba, en QEMU | Antes | Ahora |
|---|---|---|
| `tools/nt6/wddm/pantalla.py` por BIOS, 15 pruebas | 9 fallos | 0 fallos |
| `tools/nt6/wddm/pantalla.py` por UEFI, 9 pruebas | no se ve el asistente | 0 fallos |
| `tools/nt6/usb/compuesto.py`, amd64, 7 pruebas | 6 fallos | 0 fallos |
| `tools/nt6/usb/compuesto.py`, i386, 7 pruebas | no se midio | 0 fallos |
| `tools/nt6/hal/dmabuf.c`, QEMU `pc` con 5,5 GB, 13 pruebas | no llega al escritorio | 0 fallos |
| `tools/nt6/wddm/kmt.c`, 32 y 64 bits | 1 fallo | 0 fallos |
| `wddm13`, `vgamem_mb=32`, BIOS y UEFI | 0xB4; despues, 3 violaciones y salida apagada | escritorio, 0 violaciones |
| `wddm13`, `vgamem_mb=64` (la paginacion no contesta) | 0xB4 | vuelve a `BasicDisplay` |
| `modes.c` sobre `wddm13`, 3 tamanos | no se midio | 55 pruebas, 0 fallos |
| `tools/nt6/wddm/modes.c`, 32 y 64 bits | 11 modos girados | 0 fallos |

`kmt.c` fallaba solo con `BasicDisplay` puesto: su registro no tenia el nombre
del adaptador. `modes.c` vio cada tamano dos veces en la lista: `BasicDisplay`
ofrece tambien los modos girados 180 grados. Al pedir un tamano que no existe,
win32k podia quedarse con uno de esos. Ahora se listan solo con
`EDS_ROTATEDMODE`, y se elige siempre con la orientacion pedida.

En el PC real, el registro de la cuarta ISO dice que el commit lleva primaria y
`MonitorConnectivityChecks` ENFORCE, y que la cabecera 0 barre 1366x768 a 85,5
MHz por el DAC 1. Llego a 2651 v-sync y 16000 copias del escritorio sin ningun
assert ni reinicio del driver.

## Limites

- La GPU de `pantalla.py` es un `pci-testdev` que se presenta como 10DE:128B: el
  driver llega a `DxgkDdiStartDevice` y lo rechaza. Lo que pasa a partir de ahi
  con la GT 710 **solo se puede ver en el PC real**.
- `wddm13` solo comprueba lo que se ha medido del driver de NVIDIA. Los cambios
  de esa parte hay que verlos tambien en el PC real.
- En el PC real falta probar esta version arrancando por UEFI.
- Por UEFI, si la GPU llega a cambiar de modo y falla despues, `BasicDisplay`
  vuelve con el modo del firmware y la imagen puede salir rota.
- Con varias pantallas a la vez el commit sigue yendo sin primaria.
- Cada cambio de modo tarda unos 4 s en amd64 y 1,3 s en i386, igual que antes
  de estos cambios. Falta ver por que.
- `BasicDisplay` solo ofrece los tamanos que la pantalla dice admitir. Pedir
  otro no da error: win32k pone el mas parecido, como ya hacia.
- El modo sale de la BIOS de la tarjeta, ejecutada en el emulador del HAL. Se ha
  probado con la de QEMU, no con la de NVIDIA.
