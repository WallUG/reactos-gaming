# Arnes de pruebas de regresion

Ejecuta de verdad las suites de test en un invitado sin interfaz y recoge los
resultados del log de serie.

## Por que

Hasta ahora los tests de las rondas anteriores (kmtest `PsGetVersion`, apitests
`SetFileInformationByHandle`, `VistaResourceAndTimer`,
`ConvertSecurityDescriptor` y `apisetredir`) se **compilaban** pero no se
ejecutaban. Sin ejecutarlos, el arnes no puede afirmar que el shim del KSE, la
conversion de descriptores, la redireccion de API sets o las API de Vista de
file-info funcionan: solo que compilan.

Este arnes cierra ese hueco y es la puerta de regresion que necesitan los
trabajos de riesgo que quedan (Etapa 3, la migracion de los contratos del
kernel y las Etapas 4 y 5).

## Como funciona

1. La imagen se construye con `-DNT6_REGTEST=ON`. Eso anade:
   - `boot/bootdata/livecd/nt6regtest.inf`: dos entradas en el registro del
     LiveCD:
     - `HKLM\Software\ReactOS\LiveCD\Headless` (DWORD) pone el
       `userinit` en modo desatendido: se salta los dialogos del LiveCD (que
       en headless no puede contestar nadie) y arranca la sesion directamente.
       La implementacion esta en `base/system/userinit/livecd.c`
       (`IsLiveCDHeadless()`).
     - `HKLM\Software\Microsoft\Windows\CurrentVersion\Run` (REG_EXPAND_SZ)
       lanza `nt6regtest.cmd` al arrancar la sesion. El valor tiene que ser
       REG_EXPAND_SZ, porque el shell solo expande los `%VARIABLES%` en ese
       tipo (`base/shell/explorer/startup.cpp:ProcessRunKeys()`).
   - `boot/bootdata/livecd/nt6regtest.cmd`: ejecuta cada suite con
     `dbgprint --process`, que manda la salida del proceso al puerto de
     depuracion del kernel, es decir, al puerto serie. Antes de lanzar cada
     suite emite `dbgprint NT6SUITE <nombre>`. Ese marcador es lo que permite
     al arnes distinguir "la suite no fallo" de "la suite se perdio": el
     prefijo no puede empezar por guiones, porque `dbgprint` los interpretaria
     como opciones y no imprimiria nada.
   - Ninguna de las dos cosas toca las imagenes normales: solo entran cuando la
     opcion esta activa.

   **Ojo**: los `.inf` del **arbol de fuentes** van en **ASCII/UTF-8** (como
   `hivesys.inf` y `nt6regtest.inf`), **no** en UTF-16. El build los convierte
   con `utf16le_convert` (`native-utf16le`) y concatena el resultado en
   `registry.inf`, que es lo unico que ve `mkhive`
   (`sdk/cmake/CMakeMacros.cmake`, `create_registry_hives()`). Escribir el
   `.inf` fuente en UTF-16 produce basura. Y cada `.inf` va a **una hive
   concreta**: el de `nt6regtest.inf` va en `SOFTWARE` (de ahi la clave
   `Software\ReactOS\LiveCD`), el de `hivesys-dxgkrnl.inf` en `SYSTEM`.
   `mkhive` **si crea las claves que no existian**: la del servicio `DXGKrnl`
   se creo desde cero.
2. `tools/nt6/regtest.py` arranca esa imagen en QEMU sin interfaz, con el
   puerto serie conectado a un **socket unix** (no a un fichero), y espera a que
   aparezca el marcador `NT6REGTEST-DONE`. El socket es lo que permite
   **contestar al prompt del depurador del kernel**: el lector copia todo lo
   que llega a un fichero de log (igual que antes) y, si ve `kdb:>`, envia `i`
   (Ignore) para que el invitado siga.
3. El log de serie se analiza: el framework de tests imprime una linea de
   resumen por test

   ```
   <nombre>: <n> tests executed (<n> marked as todo, <n> failures), <n> skipped.
   ```

   y las lineas `Test failed: ...` con el detalle de cada fallo.

   Cada linea se atribuye a la suite vigente, la marcada con el ultimo
   `NT6SUITE`. Los resumenes se **acumulan**: una suite puede imprimir mas de
   uno (el framework agrupa varios binarios de test bajo el mismo nombre) y
   una suite puede lanzarse mas de una vez. Sin acumular, esas ejecuciones se
   pierden en silencio.

4. Si una suite se lanza pero no imprime su linea de resumen, el arnes la
   reporta como perdida. La causa habitual es una excepcion no controlada: el
   bloque `Unhandled exception` del log lleva el codigo (`ExceptionCode:
   c0000005`) y la direccion de fallo, y el arnes lo asocia a la suite que
   estaba en curso.

## Uso

```sh
# Construir la imagen de regresion (una vez; el resto es incremental)
cmake -G Ninja -S . -B /home/demox/build-nt6-regtest \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x502 \
  -DENABLE_ROSTESTS=1 -DENABLE_ROSAPPS=1 -DNT6_REGTEST=ON
ninja -C /home/demox/build-nt6-regtest bootcdregtest

# Ejecutar las suites sobre el sistema instalado (tres arranques)
python3 tools/nt6/regtest.py \
  --iso /home/demox/build-nt6-regtest/bootcdregtest.iso --two-stages \
  --json docs/nt6/regtest.json
```

Tres cosas de esa invocacion que no son evidentes:

- **`-DENABLE_ROSTESTS=1` es obligatorio**. La opcion esta apagada por
  defecto (`modules/CMakeLists.txt`), y sin ella **no se construye ningun
  ejecutable de apitest**: el directorio `modules/rostests/apitests` no aparece
  en el arbol de compilacion, el `kernel32_apitest.exe` no existe en la imagen
  y el arnes informa de las 69 suites como perdidas, con 0 tests y 0 fallos. Es
  un fallo silencioso: el resumen parece bueno y no lo es.
- **El target es `bootcdregtest`, no `bootcd`**. Las dos imagenes llevan el
  script `nt6regtest.cmd`, pero `bootcd.ini` arranca el entorno vivo del
  LiveCD (`DefaultOS=LiveImg_Debug`) mientras que `bootcd_regtest_nt6.ini`
  arranca directamente el setup (`DefaultOS=Setup`, `TimeOut=0`). La
  instalacion desatendida solo ocurre con la segunda.
- **`--two-stages` hace tres arranques**: instalacion, OOBE y sesion. Sin el,
  el arnes solo corre una vez y las suites no llegan a ejecutarse sobre el
  sistema instalado.
- **Las suites corren sobre el sistema instalado, no sobre el CD**. Por eso un
  script que solo este en la imagen no sirve: el instalador copia lo que
  declaran `txtsetup.sif` (`[SourceDisksFiles]`) y el **cab** `reactos.cab`,
  que se genera con `native-cabman` a partir de
  `boot/bootdata/packages/reactos.dff.in` (parte estatica) mas
  `reactos.dff.dyn` (parte generada). `nt6regtest.cmd` y `AHKAppTests.cmd`
  estan listados a mano en el `.dff.in`; un `.cmd` nuevo que no este ahi
  **no llega al sistema instalado** y su suite no se lanza nunca. Los
  ejecutables de apitest si van al cab solos (`add_rostests_file` los mete en
  `reactos/bin`), asi que la forma de lanzar una suite que dependa de un
  binario condicional es guardarla **por la existencia del ejecutable**.

La variante NT 6.0 usa los mismos pasos cambiando el conjunto de exports y la
version de producto:

```sh
cmake -G Ninja -S . -B /home/demox/build-nt6-regtest-nt6 \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x600 \
  -DENABLE_ROSTESTS=1 -DENABLE_ROSAPPS=1 -DNT6_PRODUCT_VERSION=ON \
  -DNT6_REGTEST=ON
ninja -C /home/demox/build-nt6-regtest-nt6 bootcdregtest
```

El comando devuelve 0 si todas las suites pasan, 1 si alguna falla y 2 si la
tanda no llego a terminarse.

## Resultados

Con la imagen de 5.2 (`build-nt6-regtest`, sistema instalado):

```
SetFileInformationByHandle: 0 tests executed (0 marked as todo, 0 failures), 1 skipped.
VistaResourceAndTimer: 0 tests executed (0 marked as todo, 0 failures), 1 skipped.
ConvertSecurityDescriptor: 15 tests executed (0 marked as todo, 0 failures), 0 skipped.
ApiSet: 4 tests executed (0 marked as todo, 0 failures), 0 skipped.
PsGetVersion: 13 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

Las dos primeras se saltan porque el `kernel32` de 5.2 no exporta las APIs de
fichero por handle ni las de recursos y temporizador de Vista; con la imagen
que se identifica como NT 6.0 se ejecutan.

La tanda completa sobre el sistema instalado son **72 suites lanzadas** (69
distintas), **7787 tests** y **26 fallos estables** (hasta 36 si
`SetConsoleWindowInfo` falla por el estado previo de la consola), sin ninguna
suite que termine con una excepcion no controlada. Detalle en
`docs/nt6/BASELINE-TESTS.md`.

Con el conjunto de exports de Vista (`0x600`, version de producto 6.0) la
tanda son **70 suites, 7964 tests y 28 fallos** (69 suites, 7966 tests y 27
fallos antes de la Fase 4.1; el delta es la suite nueva mas la inestabilidad
conocida de `ServiceNetwork`), y por primera vez se ejecutan de verdad las tres
suites que en 5.2 se saltaban porque sus APIs no existen en el `kernel32` de
5.2:

```
SetFileInformationByHandle: 40 tests executed (0 marked as todo, 0 failures), 0 skipped.
VistaResourceAndTimer: 16 tests executed (0 marked as todo, 0 failures), 0 skipped.
InitOnce: 21 tests executed (0 marked as todo, 0 failures), 0 skipped.
StartDxgKrnl: 5 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

`StartDxgKrnl` es la suite del PR de la Fase 4.1: abre el SCM, arranca el
servicio `DXGKrnl` y espera a que llegue a `SERVICE_RUNNING`, y comprueba que
`%WINDIR%\system32\drivers\dxgkrnl.sys` esta instalado. La prueba de que el
driver arranco de verdad esta en el log del puerto serie, con la traza del
propio driver:

```
(drivers/wddm/dxgkrnl/dxgkrnl.c:355) DxgKrnl: DriverEntry (operativo display-only, Start=3 manual, invoca miniport si hay)
```

### La variante NT 6.0 no arrancaba: `MISMATCHED_HAL`

La variante `0x600` + `NT6_PRODUCT_VERSION=ON` se quedaba en
`Fatal System Error: 0x00000079` durante la **etapa de instalacion**, antes de
llegar al OOBE. La causa es que el version que informa el cargador tiene que
coincidir con la del kernel:

- `ntoskrnl/ex/init.c:770-791` (`ExpIsLoaderValid`) rechaza un cargador cuya
  version principal sea menor que la del kernel, y
  `ntoskrnl/ex/init.c:950-956` lanza
  `KeBugCheckEx(MISMATCHED_HAL, 3, Extension->Size, MajorVersion, MinorVersion)`.
- La version la toma el cargador del **`BootType`** de la entrada de arranque
  (`boot/freeldr/freeldr/ntldr/winldr.c:105-106`), y hay dos rutas que lo
  fijaban a 5.2 sin condiciones:
  - `boot/freeldr/freeldr/ntldr/setupldr.c`: el cargador de setup pasaba
    `_WIN32_WINNT_WS03` tanto a `AllocateAndInitLPB()` como a
    `LoadAndBootWindowsCommon()`.
  - `base/setup/lib/utils/bldrsup.c`: la entrada que escribe el instalador en
    el disco ponia `BootType=Windows2003`.

Las dos usan ahora una macro que depende de `NT6_PRODUCT_VERSION`
(`SETUPLDR_VERSION_TO_BOOT` y `BOOTSTORE_OS_BOOTTYPE`), de modo que la version
que se informa es la del producto que se compilo. La ruta de arranque de
Windows ya estaba adaptada desde antes (`bootcd.ini` con `BootType=WindowsVista`
y el aviso de `winldr.c:1224`): lo que faltaba era la ruta de setup.

## Diagnóstico (revisado con el log de la ejecucion manual)

El log de una ejecucion manual de la variante NT 6.0 corrige dos puntos del
diagnostico inicial:

- **El shell si arranca** cuando hay alguien que conteste al dialogo del
  `userinit` del LiveCD: en el log hay actividad real de explorer (comctl32,
  shlexec, shlwapi, setupapi, perfil de usuario). El error de las clases
  versionadas aparece ahi y **no es fatal**: user32 lo recupera con el
  fallback `RegisterClassNameW` de comctl32 (`win32ss/user/user32/windows/class.c:208`),
  que es justamente el mecanismo que existe para dar de alta las clases
  versionadas bajo demanda.
- **El LiveCD no puede usarse en headless**: su `userinit` (`base/system/userinit/livecd.c`)
  muestra un dialogo "Instalar / Ejecutar LiveCD" y hasta que alguien lo
  pulse no arranca el shell. Con `-display none` el dialogo es invisible y el
  entorno se queda en el wizard de syssetup.

Por eso el arnes tiene dos caminos, y los dos fallan por motivos concretos:

| Camino | Estado |
| --- | --- |
| LiveCD (entorno vivo) | bloqueado: el shell no arranca sin pulsar el dialogo, asi que ni la clave `Run` ni el valor `Shell` se llegan a procesar |
| ISO de regresion (instalacion desatendida) | instala (390 MB en el disco) pero **el sistema instalado no arranca**: freeldr no puede leer las hives (`SYSTEM.LOG is corrupt`, `LogFileSize is 0`) |

Ademas, el `Run` del shell solo expande `%VARIABLES%` si el valor es
**REG_EXPAND_SZ**; con REG_SZ el comando falla en silencio. Y `BootExecute` si
funciona (SMSS lo ejecuta) pero solo acepta imagenes *nativas*.

## Resumen de las vías probadas

Se probaron cuatro vías de arranque desde el entorno vivo del LiveCD:

| Vía | Resultado |
| --- | --- |
| Clave `Run` del registro | no se procesa: el shell no llega a arrancar |
| Servicio del SCM | no arranca: el SCM usa su propia base de datos (`services.db`), no el registro |
| `BootExecute` del Session Manager | **se ejecuta**, pero SMSS solo acepta imágenes *nativas*: `cmd.exe` da `STATUS_INVALID_IMAGE_FORMAT` (0xc000007b) |
| Valor `Shell` de Winlogon | el LiveCD usa su propio `userinit` (`base/system/userinit/livecd.c`), que muestra un diálogo "Instalar / Ejecutar LiveCD" y no lee ese valor |

La causa de fondo era que el `userinit` del LiveCD espera a que alguien pulse
un botón, así que en headless el shell no se lanza nunca. Con el modo
desatendido (`IsLiveCDHeadless()`) eso ya no hace falta: el `userinit` salta
los diálogos y arranca la sesión, el shell procesa la clave `Run` y las suites
se ejecutan.

### Lo que el modo desatendido destapa

- **La instalacion dejaba las hives vacias**: en un arranque de *setup* el
  Configuration Manager se ponia en `CmpNoWrite = TRUE` (porque el arranque es
  en modo PE) y descartaba en silencio todas las escrituras de las hives. El
  instalador creaba `SYSTEM`, `SOFTWARE` y `DEFAULT` de 0 bytes, informaba
  "instalacion correcta", y el sistema instalado no arrancaba porque freeldr
  no podia leer el registro (`SYSTEM.LOG is corrupt`). Arreglado en
  `ntoskrnl/config/cmlazy.c`: en un arranque de setup las escrituras se
  permiten.
- **`LookupAccountNameW` se colgaba** (access violation) cuando el llamante
  pasaba `NULL` como `ReferencedDomainName`, que es un uso legitimo (el
  llamante solo quiere el SID). Arreglado en
  `dll/win32/advapi32/sec/misc.c`.

### Lo que no es un bloqueo

El error `Class "6.0.2600.2982!Static" not found` que aparece en el log **no
es fatal**: `user32` lo recupera con el fallback `RegisterClassNameW` de
`comctl32` (`win32ss/user/user32/windows/class.c:208`), que existe
precisamente para dar de alta las clases versionadas bajo demanda. En el log de
una ejecucion manual con escritorio, el shell funciona con normalidad.

## El sistema instalado (ISO de regresion)

La ISO de regresion (`bootcdregtest`) instala de forma desatendida y deja un
sistema instalable. Con el arreglo de `CmpNoWrite` (ver mas arriba) el sistema
instalado **arranca** y llega a la sesion:

```
(ntoskrnl/kd64/kdinit.c:100) Command Line: DEBUG DEBUGPORT=COM1 BAUDRATE=115200 SOS KDSERIAL
(ntoskrnl/kd64/kdinit.c:103) ARC Paths: multi(0)disk(0)rdisk(0)partition(1) \ ... \Windows\
```

Y las suites se ejecutan en el. El flujo son tres arranques:

1. **Instalacion**: el setup de texto instala y reinicia el equipo.
2. **OOBE**: el `syssetup` del sistema instalado hace su trabajo (crear el
   usuario, registrar los DLLs) y reinicia el equipo al terminar. En un setup
   desatendido no muestra ningun dialogo modal, que si no, se quedaria
   parado a mitad.
3. **Sesion**: el shell procesa la clave `RunOnce` (que el OOBE escribio) y
   lanza el script del arnes.

Para que todo eso funcione hizo falta arreglar cuatro cosas:

- El OOBE no puede mostrar dialogos modales en un setup desatendido (se
  quedaba esperando a que alguien los cerrara).
- El shell tiene que procesar la clave `RunOnce` en **todos** los inicios de
  sesion, no solo en el primero: el OOBE la escribe despues de que el shell
  haya procesado las claves de inicio, asi que con el comportamiento anterior
  no se ejecutaba nunca.
- El script tiene que ir **dentro del cabinet** (`reactos.dff.in`): el
  instalador copia al sistema el contenido del cabinet, no los ficheros
  sueltos del CD.
- El cabinet tiene que **reconstruirse** cuando cambia un fichero empaquetado.
  Antes no lo hacia: `reactos.dff` solo concatena listas de ficheros, asi que
  su contenido no cambia, `copy_if_different` conservaba su fecha y
  `reactos.cab` se quedaba con la version anterior del script. Una correccion
  del arnes necesitaba una reconstruccion completa para llegar a la imagen.
  Ahora los ficheros de `reactos.dff.in` se declaran como dependencia del
  cabinet (`boot/bootdata/packages/CMakeLists.txt`).

La linea base del sistema instalado esta en `docs/nt6/BASELINE-TESTS.md`:
7787 tests y 26 fallos en 5.2, y 7966 tests y 27 fallos en la variante NT 6.0,
frente a los 258 del entorno vivo del LiveCD.

## Limitaciones

- El arnes tiene dos modos. Con `--two-stages` corre sobre el **sistema
  instalado** (tres arranques: instalacion, OOBE y sesion), que es la linea base
  real. Sin el, corre sobre el **entorno vivo del LiveCD**, que no cubre el
  arranque de la instalacion ni el cambio de usuario y tiene muchos mas fallos
  (258 frente a 26) por las limitaciones del entorno, no del codigo.
- El modo desatendido solo affects al LiveCD: en una instalacion normal el
  `userinit` arranca el shell como siempre.
- El kmtest necesita arrancar su driver (`kmtest_drv.sys`); el `kmtest.exe` lo
  crea y lo arranca solo.
- El arnes **responde al prompt `kdb:`**. El puerto serie es un socket, no un
  fichero, y el lector de `tools/nt6/regtest.py` envia `i` (Ignore) cuando ve
  `kdb:>`, de modo que un invitado que se para en el depurador del kernel (por
  ejemplo, con el heap Assert de `sdk/lib/rtl/heap.c:448`) sigue en vez de
  perder la tanda entera. Antes el puerto serie era `file:`, solo de salida:
  el prompt se quedaba esperando y el arnes se comia el tiempo de espera
  entero sin decir nada. Queda el caso de un prompt que **no** sea `kdb:` (por
  ejemplo, una pregunta de `kdb` que no admita `i`), que sigue necesitando una
  ejecucion manual con la entrada "ReactOS (RosDbg)" (`/KDSERIAL`), la unica
  que acepta entrada por el puerto serie (`ntoskrnl/kd/kdmain.c:36-39`).
  - El lector **reintenta** la respuesta cada 2 s: `KdpFlushTerminalInput()`
    (`ntoskrnl/kd/kdprompt.c:62`) descarta lo que llega antes de que el
    depurador entre en `KdIoReadLine()`, asi que un unico envio puede
    perderse.
  - El arnes **detecta el estancamiento**: si el log de serie deja de crecer
    durante `STALL_TIMEOUT` (300 s por defecto) mata al invitado y reporta
    `terminado: False` con la suite que faltaba en `sin resumen`, en vez de
    esperar el timeout entero. Sirve para distinguir "el invitado se cuelgo"
    de "una suite tarda muchisimo".
