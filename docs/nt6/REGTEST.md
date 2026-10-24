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

   **Ojo**: los `.inf` que se pasan a `mkhive` tienen que estar en UTF-16LE con
   BOM, o su contenido se ignora en silencio (ver
   `sdk/cmake/CMakeMacros.cmake`, `create_registry_hives()`). Ademas, `mkhive`
   solo crea valores bajo claves que ya existen, asi que la clave
   `Software\ReactOS\LiveCD` tiene que ir en la hive `SOFTWARE`.
2. `tools/nt6/regtest.py` arranca esa imagen en QEMU sin interfaz, con el
   puerto serie a un fichero, y espera a que aparezca el marcador
   `NT6REGTEST-DONE`.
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
ninja -C /home/demox/build-nt6-regtest bootcd

# Ejecutar las suites
python3 tools/nt6/regtest.py \
  --iso /home/demox/build-nt6-regtest/bootcd.iso \
  --json docs/nt6/regtest.json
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
7767 tests y 25 fallos, frente a los 258 del entorno vivo del LiveCD.

## Limitaciones

- La imagen del arnes es el **entorno vivo** del LiveCD, no una instalacion: no
  cubre el arranque de la instalacion ni el cambio de usuario. Para eso esta la
  ISO de regresion (`bootcdregtest`), que instala de forma desatendida, pero
  tarda mucho mas y su salida va a la consola y no al puerto de serie.
- El modo desatendido solo affects al LiveCD: en una instalacion normal el
  `userinit` arranca el shell como siempre.
- El kmtest necesita arrancar su driver (`kmtest_drv.sys`); el `kmtest.exe` lo
  crea y lo arranca solo.
