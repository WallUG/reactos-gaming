# Etapa 6 del plan: migracion del kernel

Esta es la definicion de la **Etapa 6** del plan original
(`/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md`): "Migracion del kernel
como ultimo gran componente". El objetivo del plan es "integrar las
primitivas NT 6.0 restantes y activar el nuevo comportamiento del nucleo de
forma controlada", y la salida verificable es "el kernel inicia, ejecuta
procesos, administra memoria y dispositivos, y supera pruebas de estres y
regresion con las nuevas interfaces".

El plan avisa de que esta es la etapa de **riesgo alto** y la mas larga
(12-24+ meses). Por eso se hace **una rebanada vertical por vez**, cada una
con su criterio de aceptacion escrito antes de tocar codigo, su prueba
propia y su verificacion en las dos lineas base (`0x502` y `0x600`).

## 1. Que exige el plan, y que hay ya

| Punto del plan | Estado | Evidencia |
| --- | --- | --- |
| Portar las diferencias pendientes de `ke`, `mm`, `ob`, `ps`, `io`, `ex`, `se` y `cm`, segun el inventario real | empezada | La primera rebanada (E6.1) implementa la numeracion de procesadores del kernel (`ke`): `KeGetProcessorNumberFromIndex` y `KeGetProcessorIndexFromNumber` (seccion 2). La segunda (E6.2) implementa la enumeracion con grupos: `KeQueryActiveGroupCount`, `KeQueryMaximumGroupCount`, `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCountEx`, `KeQueryGroupAffinity`, `KeGetCurrentProcessorNumberEx` y `KeQueryMaximumProcessorCount` (seccion 3). La tercera (E6.3) implementa la afinidad por hilo (seccion 4), la cuarta (E6.4) los nodos de procesador (seccion 5), la quinta (E6.5) las relaciones entre procesadores (seccion 6), la sexta (E6.6) los avisos de processor hot-add (seccion 7), la septima (E6.7) el DPC dirigido a un procesador concreto (seccion 8) y la octava (E6.8) el estado extendido de los registros (seccion 9) |
| Revisar llamadas de sistema, estructuras de procesos e hilos, gestion de memoria, sincronizacion y ABI de controladores | parcial | La ABI de controladores ya tiene su propio camino (`docs/nt6/CONTRATOS-NT6.md` y la Etapa 5). Las estructuras de procesos e hilos y la gestion de memoria del kernel siguen sin tocar |
| Integrar HAL, inicializacion, interrupciones y **gestion de procesadores** | parcial | E6.1 da la numeracion de procesadores, E6.2 la enumeracion con grupos, E6.3 la afinidad por hilo, E6.4 los nodos de procesador, E6.5 las relaciones entre procesadores, E6.6 los avisos de hot-add, E6.7 el DPC dirigido y E6.8 el estado extendido de los registros. El HAL, la inicializacion y el camino de interrupciones siguen sin tocar |
| Arrancar primero en maquinas virtuales y configuraciones minimas | hecha | Toda la verificacion de esta etapa se hace con `qemu-system-i386` (`tools/nt6/regtest.py` y `tools/nt6/smoke.py`), sobre el LiveCD y sobre el sistema instalado |
| Activar progresivamente las funcionalidades nuevas, manteniendo una ruta de inversion mientras sea viable | parcial | Cada API nueva del kernel se exporta con `-version=0x600+`, asi que el conjunto de exportaciones de 5.2 no cambia y la variante de 5.2 sigue siendo la ruta de inversion |

El inventario deprimido de la etapa sale del contraste entre las cabeceras
del XDK del arbol (`sdk/include/xdk/kefuncs.h`) y el `.spec` del kernel
(`ntoskrnl/ntoskrnl.spec`): hay 37 primitivas `Ke*` declaradas para modo
kernel que el kernel **no exporta**, y la mayoria son de la familia de
procesadores y de afinidad que Windows 7 introdujo con los grupos de
procesadores. **E6.1 a E6.8 han cerrado veintitres de ellas** (las dos de
numeracion, las siete de enumeracion, las cuatro de afinidad por hilo, las
cuatro de nodos de procesador, la de relaciones entre procesadores, las dos de
avisos de processor hot-add, la del DPC dirigido y las dos del estado
extendido de los registros); lo que queda ya no es de
esta familia: son primitivas de timers, de caches y de contadores de hardware.

## 2. Rebanada E6.1: la numeracion de procesadores del kernel

### 2.1 Por que esta rebanada

Windows Vista dividio el conjunto de procesadores en **grupos**, y con ello
la forma de preguntar "cual es el procesador que me toca" cambio: el numero
de un procesador ya no es un entero, sino una estructura `PROCESSOR_NUMBER`
con el grupo y el numero dentro del grupo. Para eso el kernel de Windows 7
anadio la pareja de primitivas que traduce entre las dos formas:

- `KeGetProcessorNumberFromIndex(ULONG ProcIndex, PPROCESSOR_NUMBER ProcNumber)`
- `KeGetProcessorIndexFromNumber(PPROCESSOR_NUMBER ProcNumber)`

En el arbol de ReactOS las dos estaban **declaradas y sin implementar**: los
prototipos viven en `sdk/include/xdk/kefuncs.h` (dentro del bloque
`_WDMDDK_`), no hay ninguna definicion en `ntoskrnl/` y no hay ninguna
exportacion en `ntoskrnl/ntoskrnl.spec`. `docs/nt6/ETAPA5.md` (seccion 1) las
listaba explicitamente como pendientes: *"Pendiente:
`KeGetProcessorIndexFromNumber`, declarado en `sdk/include/xdk/kefuncs.h:1342`
y sin implementar"* (la linea 1342 era esa antes de esta rebanada; ahora el
prototipo esta en la 1344).

Es la rebanada mas pequena que puede cerrar el bloque de **gestion de
procesadores** que pide el plan, y es la base de todo lo demas de esa
familia: sin una numeracion de procesados fiable no se puede portar ni la
afinidad por hilo ni los grupos.

### 2.2 Que se implementa

**Kernel**

1. `KeGetProcessorNumberFromIndex()` (`ntoskrnl/ke/processor.c:77`) y
   `KeGetProcessorIndexFromNumber()` (`ntoskrnl/ke/processor.c:102`), junto a
   `KeQueryActiveProcessors()`, que ya vivia en ese fichero.
2. Un auxiliar privado `KiCountActiveProcessors()`, que cuenta los bits
   activos de `KeActiveProcessors`.
3. Las dos exportaciones en `ntoskrnl/ntoskrnl.spec:596-597`, en su sitio
   alfabetico (despues de `KeGetPreviousMode`), con `-version=0x600+`.
4. `NTKERNELAPI` en los dos prototipos de `sdk/include/xdk/kefuncs.h:1334` y
   `:1341`, que hasta ahora los declaraba sin el atributo de exportacion.

**Pruebas**

5. Una suite propia `KeProcessorNumber` con el patron de los drivers en modo
   kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver hace
   las comprobaciones en modo kernel y la parte de modo usuario solo carga
   el driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

### 2.3 La semantica y sus desviaciones

La validez de un indice se decide con el **numero de procesadores
activos**, que es lo mismo que hace `KeQueryActiveProcessorCount()` en la
biblioteca `ntoskrnl_vista` (`sdk/lib/drivers/ntoskrnl_vista/ke.c:15`).

| Entrada | Resultado |
| --- | --- |
| Indice menor que el numero de procesadores activos | `STATUS_SUCCESS` y un `PROCESSOR_NUMBER` con `Group` 0, `Number` igual al indice y `Reserved` 0 |
| Indice mayor o igual que el numero de procesadores activos | `STATUS_INVALID_PARAMETER`, sin escribir un numero |
| `PROCESSOR_NUMBER` con `Group` distinto de 0 | El centinela `MAXIMUM_PROCESSORS` |
| `PROCESSOR_NUMBER` con `Number` fuera de rango | El centinela `MAXIMUM_PROCESSORS` |

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D23**: ReactOS **no tiene grupos de procesadores**, asi que el grupo es
  siempre 0 y cualquier otro grupo es un numero invalido. En Windows 7 con
  mas de 64 procesadores hay grupos de verdad.
- **D24**: el centinela de error es `MAXIMUM_PROCESSORS` **del arbol** (32 en
  x86, porque `KAFFINITY` es de 32 bits), no el 64 del WDK de Windows.
- **D25**: las dos primitivas son **APIs de Windows 7** en el SDK de Windows
  (estan bajo `#if (NTDDI_VERSION >= NTDDI_WIN7)`), pero el proyecto solo
  tiene dos conjuntos de exportaciones (`0x502` y `0x600`), asi que se
  exportan con `-version=0x600+`. El driver de la suite compila con
  `_WIN32_WINNT=0x601`, que es el nivel de SDK que las declara.

### 2.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeProcessorNumber_drv.c` hace **14
comprobaciones**:

- el kernel reporta al menos un procesador activo, y el numero de
  procesadores activos coincide con `KeNumberProcessors`;
- el viaje de ida y vuelta de **todos** los procesadores activos: el indice
  da su `PROCESSOR_NUMBER` (`Group` 0, `Number` igual al indice,
  `Reserved` 0) y esa estructura devuelve el mismo indice;
- un indice fuera de rango (el primero invalido y `MAXIMUM_PROCESSORS`)
  devuelve `STATUS_INVALID_PARAMETER`;
- un `Group` distinto de 0 devuelve el centinela;
- un `Number` fuera de rango devuelve el centinela;
- el procesador que ejecuta la prueba es uno de los validos y esta en la
  mascara de activos.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene las dos funciones. El nombre de la suite
ademas esta en la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_PROCESSOR_NUMBER_TEST`, que solo se define en ese mismo caso: en la
build de 5.2 el test no existe, ni en el binario ni en el arnes.

### 2.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. Las dos funciones existen en `ntoskrnl/ke/processor.c` y se exportan con
   `-version=0x600+`: dos entradas en el `.def` de la build de 0x600 y
   **cero** en el de 0x502 (el conjunto de exports de 5.2 no cambia).
4. La suite propia `KeProcessorNumber` da **0 fallos**.
5. Regresion `0x600`: **80 suites** (79 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 2.6 Commit

| Hash | Commit |
| --- | --- |
| `c48178ae4b0` | `[NT6] Implementa la numeracion de procesadores en el kernel` (E6.1, codigo) |
| `fc0900da57b` | `[NT6] Documenta la rebanada de numeracion de procesadores` (E6.1, documentacion) |

### 2.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeGetProcessorIndexFromNumber` (ord 576) y `KeGetProcessorNumberFromIndex` (ord 577). `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Regresion 0x600 (`/tmp/opencode/e6run2/reg.json`) | **80 suites**, 8162 checks, `KeProcessorNumber` 14 checks / **0 fallos**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base, ninguno nuevo) |
| Regresion 0x502 (`/tmp/opencode/e6run502/reg.json`) | **70 suites**, 7796 checks, `KeProcessorNumber` **no existe**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base) |
| Smoke (`tools/nt6/smoke.py --iso .../bootcd.iso --profile session`) | **PASS** (`passed: true`, 23.0 s) |

Los 27 fallos estables son los de siempre: `FindActCtxSectionStringW` (10),
`SystemFirmware` (10), `DefaultActCtx`, `JapaneseCalendar`,
`MultiByteToWideChar`, `SaferIdentifyLevel`, `TunnelCache`, `ServiceNetwork`
y `eventlog_supp`.

## 3. Rebanada E6.2: la enumeracion de procesadores con grupos

### 3.1 Por que esta rebanada

Windows Vista dividio el conjunto de procesadores en **grupos**, y con ello
aparecio toda una familia de consultas que preguntan por el grupo: cuantos
grupos hay, cuantos procesadores tiene cada grupo, cual es la mascara de
afinidad del grupo y cual es el numero del procesador actual con su grupo.
Las seis primitivas de esa familia, mas la primitiva sin grupos que el
kernel todavia no exportaba, estan **declaradas en el arbol y sin
implementar**: los prototipos viven en `sdk/include/xdk/kefuncs.h` (el bloque
`Win7` de las lineas 1190 a 1230 y el bloque legado de la linea 1128), no hay
ninguna definicion en `ntoskrnl/` ni exportacion en
`ntoskrnl/ntoskrnl.spec`.

Son consultas **puras**: sin estado propio, sin IRQL y sin locks, que
dependen solo de datos que el kernel ya tiene (`KeActiveProcessors`,
`KeNumberProcessors` y `KeMaximumProcessors`). Es la continuacion natural
de E6.1 y deja cerrada la parte de *enumeracion* de la familia de
procesadores. La **afinidad por hilo** (`KeSetSystemAffinityThreadEx`,
`KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread`,
`KeRevertToUserGroupAffinityThread`) queda para **E6.3**, porque ahi ya hay
estado por hilo y contrato de transicion.

### 3.2 Que se implementa

**Kernel**

1. Las seis primitivas de enumeracion con grupos y `KeQueryMaximumProcessorCount`
   en `ntoskrnl/ke/processor.c`, junto a `KiCountActiveProcessors()`, el
   auxiliar que cuenta los bits activos de `KeActiveProcessors` que ya
   existia de E6.1.
2. `KeMaximumProcessors` sale del bloque `#ifdef CONFIG_SMP` de
   `ntoskrnl/ke/processor.c` y de `ntoskrnl/include/internal/ke.h`: ahora
   esta definida en **todas** las configuraciones.
3. Las siete exportaciones en `ntoskrnl/ntoskrnl.spec` (lineas 594, 645,
   646, 648, 652, 653 y 654), en su sitio alfabetico, con `-version=0x600+`.
4. `sdk/include/xdk/kefuncs.h` **no cambia**: los siete prototipos ya
   tenian `NTKERNELAPI`.

**Pruebas**

5. Una suite propia `KeProcessorGroup` con el patron de los drivers en modo
   kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver hace
   las comprobaciones en modo kernel y la parte de modo usuario solo carga
   el driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

### 3.3 La semantica y sus desviaciones

El kernel de ReactOS **no tiene grupos de procesadores**, asi que hay
exactamente un grupo, el 0, y el resto de grupos no existen.

| Entrada | Resultado |
| --- | --- |
| `KeQueryActiveGroupCount()` | 1 |
| `KeQueryMaximumGroupCount()` | 1 |
| `KeQueryActiveProcessorCountEx(0)` | El numero de procesadores activos |
| `KeQueryActiveProcessorCountEx(1)` | 0 (el grupo no existe) |
| `KeQueryActiveProcessorCountEx(ALL_PROCESSOR_GROUPS)` | El numero de procesadores activos (la suma de todos los grupos) |
| `KeQueryMaximumProcessorCountEx(0)` | `KeMaximumProcessors` |
| `KeQueryMaximumProcessorCountEx(1)` | 0 (el grupo no existe) |
| `KeQueryMaximumProcessorCountEx(ALL_PROCESSOR_GROUPS)` | `KeMaximumProcessors` (la suma de todos los grupos) |
| `KeQueryGroupAffinity(0)` | La mascara de activos (`KeActiveProcessors`) |
| `KeQueryGroupAffinity(1)` | 0 (el grupo no existe) |
| `KeQueryGroupAffinity(ALL_PROCESSOR_GROUPS)` | 0 (no es un grupo valido aqui) |
| `KeGetCurrentProcessorNumberEx(&pn)` | El numero del procesador actual, y escribe en `pn` el grupo 0, ese numero y `Reserved` 0 |
| `KeGetCurrentProcessorNumberEx(NULL)` | El numero del procesador actual, sin escribir nada (el puntero es opcional) |
| `KeQueryMaximumProcessorCount()` | `KeMaximumProcessors` |

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D23**: ReactOS **no tiene grupos de procesadores**, asi que el grupo es
  siempre 0 y cualquier otro grupo es un numero invalido.
- **D26**: `KeQueryActiveProcessorCountEx` y `KeQueryMaximumProcessorCountEx`
  aceptan el valor especial `ALL_PROCESSOR_GROUPS` (`0xFFFF`) y devuelven la
  suma de todos los grupos, como en Windows. En este arbol, con un solo
  grupo, ese valor es el mismo que el del grupo 0. **No es opcional**: el
  WDF del arbol (`sdk/lib/drivers/wdf/kmdf/src/core/fxbugcheckcallback.cpp:1038`)
  busca `KeQueryMaximumProcessorCountEx` con `MmGetSystemRoutineAddress()` y,
  si la encuentra, la llama con `ALL_PROCESSOR_GROUPS` para saber cuantos
  procesadores hay. Sin ese caso, el WDF recibia 0, reservaba 0 bytes y el
  kernel caia en la asercion `NumberOfBytes != 0` de
  `ExAllocatePoolWithTag` (`ntoskrnl/mm/ARM3/expool.c:1922`) al cargar
  `cdrom.sys`. `KeQueryGroupAffinity` **no** acepta `ALL_PROCESSOR_GROUPS`:
  en Windows tampoco, y devuelve 0.
- **D27**: `KeMaximumProcessors` estaba definida solo bajo `CONFIG_SMP`, pero
  el LiveCD de la regresion arranca el kernel **monoprocessor**
  (`ntoskrnl.exe`, el que reporta "1 System Processor"), asi que la variable
  tiene que existir en todas las configuraciones. Su valor sigue siendo
  `MAXIMUM_PROCESSORS` y no lo cambia nadie.
- **D28**: `KeQueryMaximumProcessorCount` es una API **anterior a Windows 7**
  (esta en el bloque legado `SINGLE_GROUP_LEGACY_API` de
  `sdk/include/xdk/kefuncs.h`), pero el proyecto solo tiene dos conjuntos de
  exportaciones y el criterio de la rebanada es que el de 5.2 **no cambia**,
  asi que va con `-version=0x600+` como las otras seis.

### 3.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeProcessorGroup_drv.c` hace **21
comprobaciones en modo kernel** (22 checks con el del modo usuario, que
comprueba que el driver se carga):

- el kernel informa de **un** grupo activo y de **un** grupo maximo;
- el numero de procesadores activos del grupo 0 coincide con el numero de
  bits activos de `KeQueryActiveProcessors()` y con `KeNumberProcessors`;
- un grupo inexistente (1) no tiene procesadores activos;
- `ALL_PROCESSOR_GROUPS` da el mismo numero de activos que el grupo 0;
- el maximo del grupo 0 coincide con `KeQueryMaximumProcessorCount()` y con
  `MAXIMUM_PROCESSORS`, y no es menor que el numero de activos;
- un grupo inexistente (1) no tiene maximo;
- `ALL_PROCESSOR_GROUPS` da el mismo maximo que el grupo 0;
- la afinidad del grupo 0 es la mascara de activos, un grupo inexistente no
  tiene afinidad y `ALL_PROCESSOR_GROUPS` tampoco es un grupo valido para
  la afinidad;
- `KeGetCurrentProcessorNumberEx(&pn)` devuelve el indice del procesador
  actual y escribe en `pn` el grupo 0, ese indice y `Reserved` 0;
- `KeGetCurrentProcessorNumberEx(NULL)` devuelve el mismo indice y no da
  error.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene las siete funciones. El nombre de la suite
ademas esta en la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_PROCESSOR_GROUP_TEST`, que solo se define en ese mismo caso: en la
build de 5.2 el test no existe, ni en el binario ni en el arnes.

### 3.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. Las siete funciones existen en `ntoskrnl/ke/processor.c` y se exportan con
   `-version=0x600+`: siete entradas nuevas en el `.def` de la build de 0x600
   y **cero** en el de 0x502 (el conjunto de exports de 5.2 no cambia).
4. La suite propia `KeProcessorGroup` da **0 fallos**.
5. Regresion `0x600`: **81 suites** (80 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 3.6 Commit

| Hash | Commit |
| --- | --- |
| `f4c20719a6f` | `[NT6] Implementa la enumeracion de procesadores con grupos` (E6.2, codigo) |
| `830d5244db9` | `[NT6] Documenta la rebanada de enumeracion de procesadores con grupos` (E6.2, documentacion) |

### 3.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeGetCurrentProcessorNumberEx` (ord 574), `KeQueryActiveGroupCount` (623), `KeQueryActiveProcessorCountEx` (624), `KeQueryGroupAffinity` (626), `KeQueryMaximumGroupCount` (628), `KeQueryMaximumProcessorCount` (629), `KeQueryMaximumProcessorCountEx` (630). `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Regresion 0x600 (`/tmp/opencode/e6run2c/reg.json`) | **81 suites**, 8184 checks, `KeProcessorGroup` 22 checks / **0 fallos**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base, ninguno nuevo) |
| Regresion 0x502 (`/tmp/opencode/e6run502b/reg.json`) | **70 suites**, 7796 checks, `KeProcessorGroup` **no existe**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base) |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, 109.9 s) |

Los 27 fallos estables son los de siempre: `FindActCtxSectionStringW` (10),
`SystemFirmware` (10), `DefaultActCtx`, `JapaneseCalendar`,
`MultiByteToWideChar`, `SaferIdentifyLevel`, `TunnelCache`, `ServiceNetwork`
y `eventlog_supp`.

### 3.8 El hallazgo que casi rompe la rebanada

La **primera** regresion de esta rebanada **no llego a las suites**: el tercer
arranque (el del sistema instalado) murio en una asercion del kernel:

```
*** Assertion failed: NumberOfBytes != 0
***   Source File: ntoskrnl/mm/ARM3/expool.c, line 1922
...
<wdf01000.sys:937c2 (_FX_DRIVER_TRACKER_CACHE_AWARE::Register)>
<wdf01000.sys:93986 (FxRegisterBugCheckCallback)>
<cdrom.sys:8d7c (cdrom.c:121 (DriverEntry))>
```

La causa era el WDF: `FX_DRIVER_TRACKER_CACHE_AWARE::Register()` busca
`KeQueryMaximumProcessorCountEx` con `MmGetSystemRoutineAddress()` y, si la
encuentra, la llama con `ALL_PROCESSOR_GROUPS`. Con la implementacion
inicial (que devolvia 0 para todo grupo distinto del 0) el WDF recibia 0,
reservaba 0 bytes y el kernel caia en la asercion. Antes de esta rebanada
esa API **no estaba exportada**, asi que el WDF caia en su rama de reserva
y usaba `KeNumberProcessors`.

El arreglo es el caso `ALL_PROCESSOR_GROUPS` de las dos funciones de cuenta
(D26), que ademas es lo que hace Windows. Es la razon por la que el
`ALL_PROCESSOR_GROUPS` no es un detalle: exporting una API cambia el
comportamiento de los consumidores in-tree que la buscan por nombre.

## 4. Rebanada E6.3: la afinidad por hilo

### 4.1 Por que esta rebanada

Windows Vista dividio el conjunto de procesadores en grupos, y con ello
llego tambien la **afinidad por hilo**: la capacidad de que un hilo fije la
mascara de procesadores en la que corre y la restores despues. Windows 7
completo esa familia con las variantes **por grupo** y con las variantes
**Ex**, que devuelven la afinidad anterior en vez de tener que deducirla.

Las cuatro primitivas de esa familia estan **declaradas en el arbol y sin
implementar**: los prototipos viven en `sdk/include/xdk/kefuncs.h` (el bloque
`Win7` de las lineas 1106 a 1118 y el de las lineas 1283 a 1296), no hay
ninguna definicion en `ntoskrnl/` ni exportacion en `ntoskrnl/ntoskrnl.spec`.

A diferencia de E6.1 y E6.2, aqui hay **estado por hilo** y **contrato de
transicion**: la llamada de sistema cambia la afinidad efectiva del hilo y
la de reversa la restaura, asi que el par tiene que dejar el hilo como
estaba. Es la rebanada con mas superficie de las tres, porque el kernel ya
tenia las dos variantes legacy (`KeSetSystemAffinityThread` y
`KeRevertToUserAffinityThread`), que son la base natural.

**Una correccion sobre la consigna**: la tabla de la tarea daba
`KeSetSystemAffinityThreadEx` como `VOID`, pero el prototipo **del arbol**
(`sdk/include/xdk/kefuncs.h:1108`) y el de Windows devuelven `KAFFINITY`: la
afinidad **anterior** del hilo, que es justo lo que el llamador tiene que
guardar para pasarsela despues a `KeRevertToUserAffinityThreadEx`. La
consigna es no cambiar firmas, asi que se implementa la del arbol
(`KAFFINITY`) y queda documentada aqui.

### 4.2 Que se implementa

**Kernel**

1. Las cuatro primitivas en `ntoskrnl/ke/thrdobj.c`, junto a las dos
   legacy:
   - `KiSetSystemAffinity()` (`:1022`), auxiliar privado que fija la
     afinidad de sistema y **devuelve la afinidad anterior**;
   - `KiRevertToUserAffinity()` (`:1082`), auxiliar privado que restaura la
     afinidad y desactiva la de sistema;
   - `KeSetSystemAffinityThreadEx()` (`:1212`),
     `KeRevertToUserAffinityThreadEx()` (`:1149`),
     `KeSetSystemGroupAffinityThread()` (`:1223`) y
     `KeRevertToUserGroupAffinityThread()` (`:1257`).
2. Las dos legacy quedan como envoltorios finos: `KeSetSystemAffinityThread()`
   (`:1201`) y `KeRevertToUserAffinityThread()` (`:1135`) delegan en los
   auxiliares. El **comportamiento no cambia**: el cuerpo es el mismo y la
   afinidad de usuario se sigue leyendo **con el lock del dispatcher
   tomado**.
3. Las cuatro exportaciones en `ntoskrnl/ntoskrnl.spec:695,696,713,714`, en
   su sitio alfabetico, con `-version=0x600+`.
4. `sdk/include/xdk/kefuncs.h` **no cambia**: los cuatro prototipos ya
   tenian `NTKERNELAPI`.

**Pruebas**

5. Una suite propia `KeThreadAffinity` con el patron de los drivers en modo
   kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver hace
   las comprobaciones en modo kernel y la parte de modo usuario solo carga
   el driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

### 4.3 La semantica y sus desviaciones

El kernel de ReactOS **no tiene grupos de procesadores**, asi que hay
exactamente un grupo, el 0, y el resto de grupos no existen.

| Llamada | Efecto |
| --- | --- |
| `KeSetSystemAffinityThreadEx(Mask)` | Fija la afinidad de sistema del hilo (`Thread->Affinity = Mask`, `SystemAffinityActive = TRUE`), **no toca la afinidad de usuario** y **devuelve la afinidad anterior** |
| `KeRevertToUserAffinityThreadEx(Mask)` | Restaura la afinidad dada (`Thread->Affinity = Mask`), deja el procesador ideal en el de usuario y desactiva la afinidad de sistema |
| `KeSetSystemGroupAffinityThread(Aff, Prev)` | Si `Aff->Group` es 0, fija la afinidad de sistema con `Aff->Mask` y escribe en `Prev` la afinidad anterior (mascara y grupo 0) |
| `KeSetSystemGroupAffinityThread(Aff, NULL)` | Igual, pero sin escribir la afinidad anterior |
| `KeSetSystemGroupAffinityThread(Aff, Prev)` con `Aff->Group != 0` | **No hace nada**: ni toca `Prev`, ni `Thread->Affinity`, ni `SystemAffinityActive` |
| `KeRevertToUserGroupAffinityThread(Prev)` | Si `Prev->Group` es 0, restaura `Prev->Mask` y desactiva la afinidad de sistema |
| `KeRevertToUserGroupAffinityThread(Prev)` con `Prev->Group != 0` | **No hace nada**: el hilo conserva su afinidad y su estado de afinidad de sistema |

La mascara se valida con el **mismo criterio que la legacy**
(`ASSERT((Affinity & KeActiveProcessors) != 0)`), y solo en las llamadas de
fijar: las de revertir no la comprueban, para que restaurar una mascara
guardada nunca provoque un bugcheck.

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D29**: un `Group != 0` se **rechaza de forma definitiva y sin
  excepciones**: la llamada **no hace nada**. Motivo: la funcion devuelve
  `VOID`, asi que no puede devolver un estado, y una excepcion en una API
  del kernel llamada desde un driver acabaria en un bugcheck del invitado.
  El rechazo **no depende del `ASSERT`**: es un `if` normal, sin asercion,
  asi que el comportamiento es el mismo con el kernel de depuracion y con
  el de produccion.
- **D30**: las variantes `Ex` y de grupo aceptan hasta `DISPATCH_LEVEL`, como
  las legacy, aunque el SDK de Windows las anote hasta `APC_LEVEL`: el propio
  kernel las llama a ese nivel (`ntoskrnl/ke/dpc.c`, `ntoskrnl/ke/clock.c`,
  `ntoskrnl/ke/i386/irqobj.c`). Ser mas permisivo que el SDK no rompe a
  nadie que lo respete.

### 4.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeThreadAffinity_drv.c` hace **21
comprobaciones en modo kernel** (22 checks con el del modo usuario, que
comprueba que el driver se carga):

- el kernel informa de al menos un procesador activo;
- `KeSetSystemAffinityThreadEx` devuelve una afinidad anterior **no nula** y
  **dentro de la mascara de activos**;
- llamarlo **dos veces con la misma mascara** devuelve la mascara que fijo
  la primera vez: eso demuestra, sin tocar la estructura del hilo, que la
  afinidad efectiva cambio;
- el hilo sigue vivo y corre en un procesador valido
  (`KeGetCurrentPrcb()->Number`);
- `KeSetSystemGroupAffinityThread` **rellena** la afinidad anterior que le
  pasa el llamador: mascara no nula, dentro de los activos, grupo 0 y los
  tres `Reserved` a 0;
- la segunda llamada de grupo devuelve la mascara que fijo la primera;
- `KeRevertToUserGroupAffinityThread` acepta la afinidad anterior que el
  llamador posee, y despues de la reversa la llamada siguiente vuelve a
  devolver la afinidad original;
- un **grupo inexistente** (1) se rechaza **sin cambiar nada**: la afinidad
  anterior se queda con el centinela y el grupo invalido que el llamador
  habia puesto, lo que demuestra que el kernel no la toco. La misma
  llamada de reversa con un grupo inexistente tampoco cambia nada;
- al final del ciclo el hilo sigue vivo y en un procesador valido.

El rechazo del grupo invalido **no depende del `ASSERT`**, asi que la prueba
es estable en un kernel de depuracion.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene las cuatro funciones. El nombre de la suite
ademas esta en la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_THREAD_AFFINITY_TEST`, que solo se define en ese mismo caso: en la
build de 5.2 el test no existe, ni en el binario ni en el arnes.

### 4.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. Las cuatro funciones existen en `ntoskrnl/ke/thrdobj.c` y se exportan con
   `-version=0x600+`: cuatro entradas nuevas en el `.def` de la build de
   0x600 y **cero** en el de 0x502 (el conjunto de exports de 5.2 no
   cambia).
4. La suite propia `KeThreadAffinity` da **0 fallos**.
5. Regresion `0x600`: **82 suites** (81 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 4.6 Commit

| Hash | Commit |
| --- | --- |
| `894e17b443c` | `[NT6] Implementa las primitivas de afinidad por hilo del kernel` (E6.3, codigo) |
| `00b077002a8` | `[NT6] Documenta la rebanada de afinidad por hilo` (E6.3, documentacion) |

### 4.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeRevertToUserAffinityThreadEx` (ord 666), `KeRevertToUserGroupAffinityThread` (667), `KeSetSystemAffinityThreadEx` (683), `KeSetSystemGroupAffinityThread` (684). `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Regresion 0x600 (`/tmp/opencode/e6run5/reg.json`) | **82 suites**, 8206 checks, `KeThreadAffinity` 22 checks / **0 fallos**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base, ninguno nuevo) |
| Regresion 0x502 (`/tmp/opencode/e6run502c/reg.json`) | **70 suites**, 7796 checks, `KeThreadAffinity` **no existe**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base) |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, 113.0 s) |

Los 27 fallos estables son los de siempre: `FindActCtxSectionStringW` (10),
`SystemFirmware` (10), `DefaultActCtx`, `JapaneseCalendar`,
`MultiByteToWideChar`, `SaferIdentifyLevel`, `TunnelCache`, `ServiceNetwork`
y `eventlog_supp`.

### 4.8 Las dos trampas de esta rebanada

**La estructura del hilo que ve el driver no es la del kernel.** El kernel
se compila con `_WIN32_WINNT=0x502` (`NTDDI_VERSION = NTDDI_WS03SP1`), asi
que su `KTHREAD` tiene `UserAffinity` y `Affinity` **planos** (`KAFFINITY`),
mientras que un driver compilado con `_WIN32_WINNT=0x601` ve el layout de
Windows 7 (`GROUP_AFFINITY`, mas grande) y **todos los offsets a partir de
ahi se desplazan**. Por eso el driver **no lee**
`KeGetCurrentThread()->Affinity`: observa el estado por otras tres vias, que
son las unicas que valen:

1. por el **valor que devuelve** la llamada (la afinidad anterior);
2. por la **afinidad anterior que el propio llamador posee** (el puntero
   `PreviousAffinity` que le pasa al kernel);
3. por el **procesador actual**, con `KeGetCurrentPrcb()->Number`, que si es
   seguro: el campo `Number` del `KPRCB` esta antes de cualquier bloque
   condicional de `NTDDI_VERSION`, asi que su offset es el mismo en el
   kernel y en el driver.

Y el truco para demostrar que la llamada **cambio** la afinidad sin tocar
el hilo: se llama **dos veces con la misma mascara**, y la segunda tiene que
devolver la mascara que fijo la primera.

**La asercion de fastfat del OOBE no es de esta rebanada.** Una de las
corridas se quedo parada en el arranque del sistema instalado con la
asercion `IoRaiseInformationalHardError` (`STATUS_FILE_CORRUPT_ERROR`) al
leer `mf.dll`: es el **fallo de entorno ya documentado** de la etapa 5
(`/home/demox/orch/ESTADO-e5.md`), no del codigo de esta rebanada, y la
corrida siguiente lo paso sin problema. Lo que si estaba mal era el **arnes**:
`tools/nt6/regtest.py` contestaba el prompt del depurador (`kdb:>`) pero no
el del paginador (`--- Press q to abort, any other key to continue ---`), que
espera **una sola tecla** y del que el invitado no sale solo. Con el prompt
contestado, la corrida sigue en lugar de quedarse colgada.

## 5. Rebanada E6.4: los nodos de procesador

### 5.1 Por que esta rebanada

Windows Server 2008 y Windows 7 introdujeron los **nodos de procesador**
(NUMA) como la capa que sits por encima de los grupos: un nodo reune varios
grupos, y las consultas de nodo dan la afinidad de los procesadores **activos**
de un nodo y cuantos procesadores puede contener. Para eso el kernel anadio
cuatro primitivas:

- `KeQueryNodeActiveAffinity(USHORT NodeNumber, PGROUP_AFFINITY Affinity, PUSHORT Count)`
- `KeQueryNodeMaximumProcessorCount(USHORT NodeNumber)`
- `KeQueryHighestNodeNumber(VOID)`
- `KeGetCurrentNodeNumber(VOID)`

En el arbol de ReactOS su estado era distinto al de las rebanadas
anteriores: las dos primeras estaban declaradas para modo kernel
(`NTKERNELAPI`) y **no existian en ninguna parte**, y las dos ultimas
(`NTKRNLVISTAAPI`) existian **solo como copias de la biblioteca estatica**
`sdk/lib/drivers/ntoskrnl_vista/ke.c`. Esa biblioteca la enlaza el propio
kernel (`ntoskrnl/CMakeLists.txt:49`), pero el `.spec` es lo que decide que
se exporta, y ahi no estaban: asi que el kernel tenia el codigo enlazado y
**no lo exportaba**, y los drivers del arbol las usaban de la copia estatica
y no del kernel.

Por eso esta rebanada tiene **dos** trabajo: implementar las cuatro en el
kernel y **migrar** las dos que ya existian, para que haya una sola
implementacion y el kernel sea el que las exporta.

### 5.2 Que se implementa

**Kernel**

1. `KeQueryHighestNodeNumber()`, `KeGetCurrentNodeNumber()`,
   `KeQueryNodeMaximumProcessorCount()` y `KeQueryNodeActiveAffinity()` en
   `ntoskrnl/ke/processor.c`, al lado de las de E6.1 y E6.2.
2. Las cuatro exportaciones en `ntoskrnl/ntoskrnl.spec`, en su sitio
   alfabetico, con `-version=0x600+`.

**Migracion**

3. Las dos copias de `sdk/lib/drivers/ntoskrnl_vista/ke.c` se **quitan** de
   la biblioteca, con una excepcion que se explica en la seccion 5.8.

**Pruebas**

4. Una suite propia `KeProcessorNode` con el patron de los drivers en modo
   kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver hace
   las comprobaciones en modo kernel y la parte de modo usuario solo carga
   el driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

### 5.3 La semantica y sus desviaciones

ReactOS **no tiene nodos NUMA ni grupos de procesadores**, asi que hay
exactamente un nodo, el 0, que es un solo grupo (D23) y contiene **todos** los
procesadores.

| Llamada | Efecto |
| --- | --- |
| `KeQueryHighestNodeNumber()` | `0` (un solo nodo) |
| `KeGetCurrentNodeNumber()` | `0` (el procesador actual siempre esta en el nodo 0) |
| `KeQueryNodeActiveAffinity(0, Aff, Count)` | `Aff->Mask` es la mascara de los procesadores activos, `Aff->Group` es 0, los tres `Reserved` son 0, y `*Count` es el numero de procesadores activos |
| `KeQueryNodeActiveAffinity(0, NULL, Count)` | Igual, pero sin escribir la afinidad |
| `KeQueryNodeActiveAffinity(0, Aff, NULL)` | Igual, pero sin escribir el contador |
| `KeQueryNodeActiveAffinity(0, NULL, NULL)` | No hace nada y no da fallo (los dos parametros son opcionales) |
| `KeQueryNodeActiveAffinity(n != 0, ...)` | **No hace nada**: ni la afinidad ni el contador se tocan |
| `KeQueryNodeMaximumProcessorCount(0)` | La **capacidad** del nodo: `KeMaximumProcessors`, el mismo valor que `KeQueryMaximumProcessorCountEx(0)` |
| `KeQueryNodeMaximumProcessorCount(n != 0)` | `0` (ese nodo no existe) |

La pareja (maximo, activo) es la misma que la de los grupos en E6.2: el
maximo es la **capacidad** y el activo es lo que hay encendido. Por eso
`KeQueryNodeMaximumProcessorCount(0)` **no** es el numero de procesadores
activos, que es lo que da `KeQueryNodeActiveAffinity`.

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D31**: un nodo distinto de 0 en `KeQueryNodeActiveAffinity` se **rechaza
  de forma definitiva y sin excepciones**: la llamada **no hace nada** y deja
  la afinidad y el contador como los dejo el llamador. Motivo: la funcion
  devuelve `VOID`, asi que no puede devolver un estado, y una excepcion en una
  API del kernel llamada desde un driver acabaria en un bugcheck del invitado.
  El rechazo **no depende del `ASSERT`**: es un `if` normal, sin asercion.
  `KeQueryNodeMaximumProcessorCount` si puede devolver un estado, y por eso
  devuelve 0.
- **D32**: `KeQueryNodeMaximumProcessorCount(0)` devuelve la **capacidad** del
  nodo (`KeMaximumProcessors`), no el numero de procesadores activos. Es el
  mismo criterio que `KeQueryMaximumProcessorCountEx(0)` en E6.2 y deja la
  pareja (maximo, activo) coherente con la de los grupos. En Windows 7 con
  nodos de verdad, el nodo 0 tiene capacidad para un grupo entero (64
  procesadores en x64) aunque solo haya algunos encendidos.
- **D33**: las dos primitivas que estaban en la biblioteca estatica
  `ntoskrnl_vista` se **mueven al kernel**. Las copias estaticas se quedan
  **solo en la linea de 5.2** (seccion 6.8).

### 5.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeProcessorNode_drv.c` hace **22
comprobaciones en modo kernel** (23 checks con el del modo usuario, que
comprueba que el driver se carga):

- el kernel informa de al menos un procesador activo;
- el nodo mas alto y el nodo actual son el **0**;
- la afinidad del nodo 0 es la **mascara de los activos**, con el **grupo 0**
  y los tres `Reserved` a 0;
- el contador de la afinidad del nodo es el **numero de procesadores
  activos**, y coincide con el que da la familia de grupos
  (`KeQueryActiveProcessorCountEx(0)`);
- el procesador que ejecuta la prueba es uno de los activos del nodo
  (`KeGetCurrentPrcb()->Number`);
- los dos parametros de salida son **opcionales**: con `NULL` no hay fallo, y
  el otro se rellena igual;
- el maximo del nodo 0 coincide con `KeQueryMaximumProcessorCountEx(0)` y con
  `MAXIMUM_PROCESSORS`, y no es menor que el numero de activos;
- un **nodo inexistente** (1) se rechaza **sin cambiar nada**: la afinidad y
  el contador se quedan con los centinelas que el llamador habia puesto, lo
  que demuestra que el kernel no los toco, y
  `KeQueryNodeMaximumProcessorCount(1)` devuelve 0.

El rechazo del nodo invalido **no depende del `ASSERT`**, asi que la prueba
es estable en un kernel de depuracion.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene las cuatro funciones. El nombre de la suite
ademas esta en la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_PROCESSOR_NODE_TEST`, que solo se define en ese mismo caso: en la
build de 5.2 el test no existe, ni en el binario ni en el arnes.

### 5.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. Las cuatro funciones existen en `ntoskrnl/ke/processor.c` y se exportan con
   `-version=0x600+`: cuatro entradas nuevas en el `.def` de la build de
   0x600 y **cero** en el de 0x502 (el conjunto de exports de 5.2 no
   cambia).
4. En la build de 0x600 la biblioteca estatica `ntoskrnl_vista` **no** define
   las dos primitivas migradas: `classpnp` las resuelve contra la
   **exportacion del kernel**. En la de 5.2 si las define, porque el kernel de
   5.2 no las exporta.
5. La suite propia `KeProcessorNode` da **0 fallos**.
6. Regresion `0x600`: **83 suites** (82 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo). Los drivers de almacenamiento siguen cargando.
7. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
8. Smoke de la `0x600`: `passed: true`.
9. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 5.6 Commit

| Hash | Commit |
| --- | --- |
| `1d2b1aed1c4` | `[NT6] Implementa las primitivas de nodos de procesador del kernel` (E6.4, codigo) |
| `2847ee8defb` | `[NT6] Documenta la rebanada de nodos de procesador` (E6.4, documentacion) |

### 5.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeGetCurrentNodeNumber` (ord 574), `KeQueryHighestNodeNumber` (629), `KeQueryNodeActiveAffinity` (633), `KeQueryNodeMaximumProcessorCount` (634). `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Migracion | `classpnp.sys` de 0x600 importa `KeGetCurrentNodeNumber` y `KeQueryHighestNodeNumber` de `ntoskrnl.exe` (`objdump -p`); el de 0x502 las resuelve contra la copia estatica, como antes |
| Regresion 0x600 (`/tmp/opencode/e6run6/reg.json`) | **83 suites**, 8229 checks, `KeProcessorNode` 23 checks / **0 fallos**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base, ninguno nuevo) |
| Regresion 0x502 (`/tmp/opencode/e6run502d/reg.json`) | **70 suites**, 7796 checks, `KeProcessorNode` **no existe**, `missing=[]`, `crashed=[]`, **27 fallos** (los de la linea base) |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, 107.9 s) |

Los 27 fallos estables son los de siempre: `FindActCtxSectionStringW` (10),
`SystemFirmware` (10), `DefaultActCtx`, `JapaneseCalendar`,
`MultiByteToWideChar`, `SaferIdentifyLevel`, `TunnelCache`, `ServiceNetwork`
y `eventlog_supp`.

### 5.8 La migracion de la biblioteca estatica, y el obstaculo que puso

Borrar las dos copias de `sdk/lib/drivers/ntoskrnl_vista/ke.c` es lo correcto
en el modelo de la Etapa 6 (una sola implementacion, la del kernel), pero
**rompia la build de 5.2**:

```
drivers/storage/class/classpnp/xferpkt.c:78: undefined reference to `KeQueryHighestNodeNumber@0'
```

El motivo es que el unico consumidor en-tree de las dos,
`drivers/storage/class/classpnp/xferpkt.c`, las llama **por enlace** (no por
nombre, como haria el WDF con `MmGetSystemRoutineAddress`), y el kernel de
5.2 **no las exporta**, porque el conjunto de exportaciones de 5.2 no cambia
(D25, D28). El `.spec` es lo que decide que se exporta, asi que quitar las
copias de la biblioteca dejaba al driver de 5.2 sin simbolo.

La solucion es que las copias estaticas se compilen **solo cuando el kernel
no exporta las APIs**, con la condicion `DLL_EXPORT_VERSION < 0x600` (la
misma variable que `spec2def` usa para elegir el conjunto de exports,
`sdk/cmake/gcc.cmake:522`):

- en la build de **0x600** la biblioteca **no** las define, `classpnp` las
  resuelve contra la **exportacion del kernel** y hay una sola
  implementacion;
- en la build de **0x502** la biblioteca **si** las define (el kernel de 5.2
  no las exporta) y `classpnp` las resuelve como antes, sin cambios.

Las dos copias del kernel y las de la biblioteca **coinciden** en el
comportamiento (devuelven 0), asi que el cambio no altera el comportamiento
del driver de almacenamiento en ninguna de las dos lineas.

## 6. Rebanada E6.5: las relaciones entre procesadores

### 6.1 Por que esta rebanada

Windows Vista anadio `KeQueryLogicalProcessorRelationship`, la API que
responde "a que nucleo, grupo, paquete o nodo NUMA pertenece este
procesador". Es la pieza que faltaba para cerrar la gestion de procesadores:
E6.1 dio la numeracion, E6.2 los grupos, E6.3 la afinidad por hilo y E6.4 los
nodos; esta da las **relaciones** entre ellos.

En el arbol estaba declarada (`NTKERNELAPI`, en el bloque de Windows 7 de
`sdk/include/xdk/kefuncs.h`) y **no existia en ninguna parte**: no estaba en el
kernel, no estaba en la biblioteca estatica `sdk/lib/drivers/ntoskrnl_vista/`
y **ningun** fichero del arbol la llamaba. Asi que, al contrario que en E6.4,
esta rebanada **no tiene migracion**: es una API **nueva** del kernel.

Lo que el arbol **no** tiene es **topologia de CPU**: no hay deteccion de SMT,
ni de nucleos, ni de paquetes, ni de caches por procesador. Lo unico que lee
CPUID es `ntoskrnl/ke/x86x64/cpuinfo.c`, que da el comando del depurador
`cpuinfo` y no es reutilizable como API del kernel. Por eso la semantica de
esta rebanada es la de **"un nucleo por procesador, un paquete, un grupo y un
nodo"** (D36).

### 6.2 Que se implementa

**Kernel**

1. `KeQueryLogicalProcessorRelationship()` en `ntoskrnl/ke/processor.c`, al
   lado de las de E6.1, E6.2 y E6.4, con tres auxiliares que rellenan los
   tres tipos de entrada (la de procesador, la de grupo y la de nodo).
2. La exportacion en `ntoskrnl/ntoskrnl.spec`, en su sitio alfabetico, con
   `-version=0x600+`. El argumento de tipo enumerado va como `long`, porque
   `spec2def` no soporta `short`:
   `KeQueryLogicalProcessorRelationship(ptr long ptr ptr)`.

**Pruebas**

3. Una suite propia `KeLogicalProcessorRelationship` con el patron de los
   drivers en modo kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el
   driver hace las comprobaciones en modo kernel y la parte de modo usuario
   solo carga el driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

### 6.3 La semantica y sus desviaciones

#### El contrato de buffers

`Length` es **obligatorio** (`_Inout_ PULONG`, no opcional) y va **en bytes**.
El buffer es una **secuencia empaquetada** de entradas
`SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX`, y **cada entrada lleva su propio
tamanio en el campo `Size`**, porque el final de la entrada tiene una parte
variable (`GroupMask[GroupCount]`, `GroupInfo[ActiveGroupCount]`, ...).

| Llamada | Resultado |
| --- | --- |
| `Length == NULL` | `STATUS_INVALID_PARAMETER` (no se puede ni saber el tamanio) |
| `Information == NULL` (sondeo) | Se escribe el tamanio necesario en `*Length` y se devuelve `STATUS_INFO_LENGTH_MISMATCH` (**D34**) |
| `Information != NULL` y `*Length` menor que el necesario | Se escribe el tamanio necesario en `*Length`, **no se toca el buffer** y se devuelve `STATUS_BUFFER_TOO_SMALL` (**D35**) |
| `Information != NULL` y `*Length` suficiente | Se rellena el buffer, se escribe en `*Length` el tamanio **usado** y se devuelve `STATUS_SUCCESS` |

**El estado del sondeo se comprobo contra la documentacion de Microsoft**, que
es lo que pedia el criterio de aceptacion de la rebanada. La pagina de
`KeQueryLogicalProcessorRelationship` de Microsoft Learn dice, en "Remarks":
*"To determine the buffer size to allocate, initially call
KeQueryLogicalProcessorRelationship with Information = NULL and Length = 0.
In response, the routine writes the required buffer size to *Length and
returns STATUS_INFO_LENGTH_MISMATCH"*. El borrador de la rebanada proponia
`STATUS_BUFFER_TOO_SMALL` para el sondeo, asi que **no coincide** con Windows:
se usa el codigo de Windows y queda escrito como **D34**. El caso del buffer
demasiado pequeno si devuelve `STATUS_BUFFER_TOO_SMALL` (lo que pedia el
criterio de aceptacion), que tambien es una desviacion respecto de Windows,
porque Windows usa `STATUS_INFO_LENGTH_MISMATCH` para los dos casos (**D35**).

#### Las relaciones

`ProcessorNumber == NULL` significa **el procesador actual** (con
`KeGetCurrentProcessorNumberEx`, de E6.2).

| `RelationshipType` | Entradas y contenido |
| --- | --- |
| `RelationProcessorCore` | **Una** entrada: el nucleo al que pertenece el procesador. Como el arbol no detecta SMT, **cada procesador es su propio nucleo**: `Flags = 0`, `EfficiencyClass = 0`, `GroupCount = 1`, `GroupMask[0].Mask` = el bit de ese procesador, `GroupMask[0].Group = 0` |
| `RelationGroup` | **Una** entrada: el grupo al que pertenece. `MaximumGroupCount = 1`, `ActiveGroupCount = 1`, `GroupInfo[0].ActiveProcessorMask = KeActiveProcessors`, y los dos contadores con los valores de E6.2 |
| `RelationNumaNode` | **Una** entrada: el nodo, coherente con E6.4 (un solo nodo, el 0). `NodeNumber = 0`, `GroupMask` = todos los procesadores activos |
| `RelationProcessorPackage` | **Una** entrada: el paquete. El arbol no tiene multi-paquete, asi que **un solo paquete** con todos los procesadores activos, con la misma forma de `PROCESSOR_RELATIONSHIP` que el nucleo pero con la mascara de todos |
| `RelationAll` | **Todas** las anteriores, concatenadas: una entrada de nucleo por cada procesador **activo** (o solo la del procesador pedido, si `ProcessorNumber` no es `NULL`), mas la de grupo, mas la de nodo, mas la de paquete. Es la unica relacion cuyo tamanio depende del numero de procesadores |
| `RelationCache` | **Rechazada** con `STATUS_NOT_SUPPORTED`: el arbol no expone topologia de cache al kernel (**D36**) |
| `RelationProcessorDie`, `RelationNumaNodeEx`, `RelationProcessorModule` y cualquier valor desconocido | **Rechazada** con `STATUS_INVALID_PARAMETER` (**D37**) |

Los errores del **procesador** son los de D29 (rechazo limpio, sin
excepciones y sin `ASSERT`): un `Group != 0` y un `Number` por encima del
numero de procesadores activos devuelven `STATUS_INVALID_PARAMETER`.

El orden de comprobacion es: `Length == NULL` primero, luego el tipo de
relacion, luego el numero de procesador y por ultimo el tamanio del buffer.

El campo `Size` de cada entrada es la **cabecera** (`Relationship` + `Size`)
mas la **carga util** de esa entrada, que es lo que hace Windows: una entrada
de nucleo mide la cabecera mas `sizeof(PROCESSOR_RELATIONSHIP)` y la de grupo
la cabecera mas `sizeof(GROUP_RELATIONSHIP)` (**D39**). Los tamanos se miden
con `sizeof` en el codigo, nunca a mano.

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D34**: el sondeo devuelve `STATUS_INFO_LENGTH_MISMATCH`, como documenta
  Microsoft, y no `STATUS_BUFFER_TOO_SMALL` como proponia el borrador de la
  rebanada.
- **D35**: el buffer demasiado pequeno devuelve `STATUS_BUFFER_TOO_SMALL`, y no
  el `STATUS_INFO_LENGTH_MISMATCH` de Windows, que usa para los dos casos.
- **D36**: el arbol no tiene topologia de CPU: un nucleo por procesador, un
  paquete, un grupo y un nodo, y `RelationCache` rechazada con
  `STATUS_NOT_SUPPORTED`.
- **D37**: los dies, los modulos, los nodos extendidos y los valores
  desconocidos se rechazan con `STATUS_INVALID_PARAMETER`.
- **D38**: los contadores de `PROCESSOR_GROUP_INFO` son `UCHAR`, asi que el
  truncado es explicito en el codigo y lo comprueba la prueba.
- **D39**: el `Size` de cada entrada es la cabecera mas la carga util, no el
  `sizeof` de la union.

### 6.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeLogicalProcessorRelationship_drv.c` hace
las comprobaciones en modo kernel, y la parte de modo usuario comprueba que el
driver se carga:

- el kernel informa de al menos un procesador activo;
- la **llamada de sondeo** (`Information == NULL`) devuelve el tamanio
  necesario de cada relacion, no escribe nada mas y devuelve
  `STATUS_INFO_LENGTH_MISMATCH`;
- con un buffer **demasiado pequeno** se devuelve `STATUS_BUFFER_TOO_SMALL`, se
  escribe el tamanio necesario en `*Length` y **el buffer no se toca** (se
  comprueba con un patron de `0xCC` byte a byte), tanto para una relacion
  simple como para todas;
- con un buffer **suficiente** se devuelve `STATUS_SUCCESS`, `*Length` es el
  tamanio usado y **cada entrada lleva su `Size` correcto**, medido con
  `sizeof` en el propio driver;
- `RelationProcessorCore` da **una** entrada con la mascara de **ese**
  procesador, con un solo bit, y **dos procesadores nunca comparten nucleo**;
  sin `ProcessorNumber`, el nucleo es el del procesador actual;
- `RelationGroup` da **una** entrada con `MaximumGroupCount = 1`,
  `ActiveGroupCount = 1` y la mascara de **todos** los activos, y los dos
  contadores coinciden con `KeQueryMaximumProcessorCountEx(0)` y con
  `KeQueryActiveProcessorCountEx(0)`, con el truncado a `UCHAR` comprobado
  (D38);
- `RelationNumaNode` da **una** entrada con `NodeNumber = 0`, coherente con
  `KeQueryHighestNodeNumber()` de E6.4, y con la mascara de todos los activos;
- `RelationProcessorPackage` da **una** entrada con todos los procesadores
  activos;
- `RelationAll` da **varias** entradas (una por nucleo, mas la de grupo, la de
  nodo y la de paquete), su tamanio es **mayor** que el de una relacion
  simple, **cada entrada lleva su `Size`**, las entradas son las del grupo, la
  del nodo y la del paquete en ese orden, y **el total es la suma de las
  partes** (se comprueba sumando los tamanos que informa el sondeo de cada
  parte);
- `RelationCache` se rechaza con `STATUS_NOT_SUPPORTED`, y los dies, los
  modulos, los nodos extendidos y un valor desconocido con
  `STATUS_INVALID_PARAMETER`, **sin excepciones y sin `ASSERT`**;
- un `ProcessorNumber` invalido (un grupo distinto de 0, o un numero por
  encima del numero de procesadores activos) se rechaza con
  `STATUS_INVALID_PARAMETER`;
- `Length == NULL` se rechaza con `STATUS_INVALID_PARAMETER`.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene la funcion. El nombre de la suite ademas esta en
la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_LOGICAL_PROCESSOR_RELATIONSHIP_TEST`, que solo se define en ese mismo
caso: en la build de 5.2 el test no existe, ni en el binario ni en el arnes.
En la lista manual va **antes** de `KeProcessorGroup`, porque el orden es por
`strcmp` ("KeL" < "KeP").

### 6.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. La funcion existe en `ntoskrnl/ke/processor.c` y se exporta con
   `-version=0x600+`: **una** entrada nueva en el `.def` de la build de 0x600
   y **cero** en el de 0x502 (el conjunto de exports de 5.2 no cambia).
4. La suite propia `KeLogicalProcessorRelationship` da **0 fallos**.
5. Regresion `0x600`: **84 suites** (83 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 6.6 Commit

| Hash | Commit |
| --- | --- |
| `40605592cd8` | `[NT6] Implementa las relaciones entre procesadores del kernel` (E6.5, codigo) |
| `f81147b1833` | `[NT6] Documenta la rebanada de relaciones entre procesadores` (E6.5, documentacion) |

### 6.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeQueryLogicalProcessorRelationship` (ord 630, `@16`). `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Regresion 0x600 | **84 suites / 8340 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`. La suite nueva `KeLogicalProcessorRelationship` da **111 checks / 0 fallos**; `KeProcessorNode` 23/0, `KeThreadAffinity` 22/0, `KeProcessorGroup` 22/0, `KeProcessorNumber` 14/0. Los 27 fallos son los de la linea base (`/tmp/opencode/e65run3/reg.json`) |
| Regresion 0x502 | **70 suites / 7803 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, y la suite nueva **no existe** (como exige el criterio). Los 27 fallos son los de la linea base (`/tmp/opencode/e65run502/reg.json`) |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, 113.0 s, version 6.0) |

### 6.8 La trampa del prototipo invisible

El prototipo de `KeQueryLogicalProcessorRelationship` esta en el bloque de
Windows 7 de `sdk/include/xdk/kefuncs.h` (el `#if (NTDDI_VERSION >=
NTDDI_WIN7)` de la linea 1190 cierra en la 1260), y el kernel se compila con
`_WIN32_WINNT=0x502`, asi que `NTDDI_VERSION` es `NTDDI_WS03SP1` y **el kernel
no ve el prototipo**: la definicion compila sin el, y el compilador **no
comprueba los tipos** de la llamada.

Las **estructuras**, en cambio, si se ven: `ketypes.h` lo incluyen
`ntifs.template.h:1111` y `wdm.template.h:246`, y sus estructuras **no** estan
detras de una guarda de `NTDDI_VERSION`. Solo el bloque de `kefuncs.h` de
Windows 7 es invisible dentro del kernel.

El `Size` de cada entrada se mide con `sizeof`, pero **no** con el `sizeof` de
la union: la union de `SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX` es tan grande
como su miembro mayor (`GROUP_RELATIONSHIP`), asi que ese `sizeof` seria el
tamanio de la entrada de grupo y no el de la entrada de nucleo. El codigo usa
`FIELD_OFFSET(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor)` para la
cabecera, y le suma el `sizeof` del miembro que lleva la entrada (**D39**).

### 6.9 El sintoma del heap del SCM se comio dos de las tres corridas

Las dos primeras regresiones de 0x600 de esta rebanada **no llegaron a
terminar**: las corto el sintoma del heap del SCM que ya esta documentado en
`HANDOFF-AI.md` (secciones 4.13, 4.14 y 4.16), que sale en ~1 de cada 5
corridas y **ensucia la puerta de verificacion de todas las fases**.

- Corrida `/tmp/opencode/e65run`: se quedo parada en la suite `ServiceArgs`
  con `*** Assertion failed: FreeEntry->Size != 0`
  (`sdk/lib/rtl/heap.c:511`); 65 de 69 suites, `missing=['ServiceArgs']`.
- Corrida `/tmp/opencode/e65run2`: se quedo parada en la suite
  `LockServiceDatabase` con `*** Assertion failed:
  RtlTestBit(&Heap->FreeHintBitmap, HintIndex)`
  (`sdk/lib/rtl/heap.c:519`); 55 de 69 suites, `missing=['LockServiceDatabase']`.

Los dos son el **mismo** sintoma (la lista libre del heap y su bitmap de
clases desincronizados) y las dos son del **SCM**, no de esta rebanada: las
suites nuevas de `ke` van **despues** de las del SCM en el orden del arnes, asi
que ni siquiera llegaron a ejecutarse en esas dos corridas. La tercera
corrida (`/tmp/opencode/e65run3`) paso entera y con los numeros de la seccion
6.7.

La conclusion operativa es la que ya esta escrita en el handoff: la
verificacion de una rebanada se pierde sola en ~1 de cada 5 corridas, asi que
hay que **reintentar** la regresion cuando el sintoma es ese, y no confundirlo
con un fallo del codigo de la rebanada.

## 7. Rebanada E6.6: los avisos de processor hot-add

### 7.1 Por que esta rebanada

Con E6.1 a E6.5 el kernel sabe **preguntar** por los procesadores: como se
numeran, como se agrupan, como se cambia la afinidad de un hilo, a que nodo
NUMA pertenece un procesador y como se relacionan entre si. Faltaba la otra
mitad: **avisar** de que el conjunto de procesadores ha cambiado.

Windows lo hace con dos primitivas, `KeRegisterProcessorChangeCallback` y
`KeDeregisterProcessorChangeCallback`, con las que un driver se registra para
que el kernel le avise cada vez que se anade o se quita un procesador. En el
arbol las dos estaban **declaradas** (en el bloque `_WDMDDK_` de
`sdk/include/xdk/kefuncs.h`, bajo `#if (NTDDI_VERSION >= NTDDI_WS08)`, o sea
Windows Server 2008 = Windows 7), **sin atributo de exportacion** y **sin
implementar en ninguna parte**: no estaban en el kernel, no estaban en la
biblioteca estatica `sdk/lib/drivers/ntoskrnl_vista/` y **ningun** fichero del
arbol las llamaba. Asi que, como en E6.5, es una API **nueva** del kernel.

Lo que el arbol **no** tiene es **processor hot-add**: no hay forma de anadir
ni de quitar procesadores en caliente, porque `KeNumberProcessors` y
`KeActiveProcessors` se fijan en el arranque y no cambian nunca. Por eso la
semantica de esta rebanada es la de **"se avisa de los procesadores que ya
existen"**, y el aviso de un procesador **nuevo** **no llega nunca** (D41).

### 7.2 Que se implementa

**Kernel**

1. `KeRegisterProcessorChangeCallback()` y `KeDeregisterProcessorChangeCallback()`
   en `ntoskrnl/ke/processor.c`, al lado de las de E6.1, E6.2, E6.4 y E6.5, con
   tres auxiliares: el que notifica a un callback de un procesador, el que
   notifica el **fallo** de la adicion y el que recorre los procesadores que ya
   existen en las **dos rondas**.
2. La exportacion en `ntoskrnl/ntoskrnl.spec`, en su sitio alfabetico, con
   `-version=0x600+`:
   `KeRegisterProcessorChangeCallback(ptr ptr long)` y
   `KeDeregisterProcessorChangeCallback(ptr)`.
3. El atributo `NTKERNELAPI` en los dos prototipos de
   `sdk/include/xdk/kefuncs.h`: sin el, el driver **no** los resuelve contra la
   exportacion del kernel (el atributo es lo que hace que la llamada compile
   como `__imp_`, como en E6.1). Las firmas **no** cambian.
4. La etiqueta `TAG_KPCC` ('CCPK') en `ntoskrnl/include/internal/tag.h`.

**Pruebas**

5. Una suite propia `KeProcessorChangeCallback` con el patron de los drivers en
   modo kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver hace
   las comprobaciones en modo kernel y la parte de modo usuario solo carga el
   driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

### 7.3 La semantica y sus desviaciones

#### El registro de los callbacks

- `KeRegisterProcessorChangeCallback(CallbackFunction, CallbackContext, Flags)`
  **registra** el callback y devuelve un **handle** (no `NULL`). Si
  `CallbackFunction` es `NULL`, o si no hay memoria para el registro, devuelve
  `NULL` (fallo), como documenta Microsoft.
- El **handle** es **la propia entrada del registro**: un puntero a un
  `LIST_ENTRY` con el contexto y la funcion, reservado en el pool no paginado
  con la etiqueta `TAG_KPCC` y liberado al deregistrar. El llamador no lo puede
  interpretar, solo lo pasa de vuelta (**D43**).
- Si `Flags` tiene el bit `KE_PROCESSOR_CHANGE_ADD_EXISTING`, el kernel
  **notifica los procesadores que ya existen**, **de forma sincrona, dentro de
  la llamada de registro**, como documenta Microsoft, y en **dos rondas
  separadas**:
  - **primera ronda**: una llamada al callback por cada procesador **activo**,
    con `State == KeProcessorAddStartNotify`;
  - **segunda ronda**: otra llamada por cada procesador **activo**, con
    `State == KeProcessorAddCompleteNotify`.

  Todas las notificaciones de "empieza" van **antes** que todas las de
  "completo". El contexto lleva `NtNumber` = el numero del procesador,
  `ProcNumber` = su `PROCESSOR_NUMBER` (grupo 0) y `Status` =
  `STATUS_SUCCESS`.
- Si el callback **informa de un error** en una notificacion de
  `KeProcessorAddStartNotify` (escribiendo un estado de error en
  `OperationStatus`), el kernel **para la primera ronda** y hace la **ronda de
  fallo**: llama al callback con `State == KeProcessorAddFailureNotify` por
  cada procesador **ya notificado**, **excluyendo** el que informo del error.
  Es el camino que documenta Microsoft.
- Si `Flags` **no** tiene ese bit, el callback se registra y **no se llama
  nunca** en este kernel (no hay hot-add).
- `KeDeregisterProcessorChangeCallback(CallbackHandle)` **quita** el callback
  del registro y libera su entrada. Si el handle no es del kernel (o es
  `NULL`), **no hace nada**: ni excepcion, ni estado, ni crash (**D42**), con el
  mismo criterio que D29 y D31.
- Los dos prototipos declaran **IRQL hasta `APC_LEVEL`**, asi que el registro
  se protege con un **spin lock del kernel** (`KeAcquireSpinLock` /
  `KeReleaseSpinLock`, que en x86 resuelven al `KfAcquireSpinLock` del HAL).
  La **notificacion** se hace **fuera** del lock y en el **IRQL del llamante**,
  porque el typedef del callback es `_IRQL_requires_same_`.

#### El aviso de "anadido" que nunca llega

En este kernel **no hay hot-add**, asi que los estados
`KeProcessorAddStartNotify` y `KeProcessorAddCompleteNotify` solo se ven en el
momento del registro, por el camino de `KE_PROCESSOR_CHANGE_ADD_EXISTING`.
Documentado como desviacion (**D41**): **un consumidor que espere el aviso de
un procesador nuevo no lo recibira nunca**.

#### El layout del contexto de la notificacion

La estructura `KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT` **del kernel** (la de
`sdk/include/xdk/ketypes.h:410`) **no** tiene el miembro `ProcNumber`, porque
el kernel se compila con `_WIN32_WINNT=0x502` y ese miembro esta detras de
`#if (NTDDI_VERSION >= NTDDI_WIN7)`. La estructura **del driver** (compilado
con `_WIN32_WINNT=0x601`) **si** lo tiene: 16 bytes en vez de 12.

El kernel rellena el contexto con **su propio layout**, el del nivel de SDK de
la API (`NTDDI_WS08` = `NTDDI_WIN7`), o sea **con** `ProcNumber`: el puntero
que se pasa al callback es el de una estructura de 16 bytes, que es lo que
espera cualquier llamante que pueda ver el prototipo (el prototipo y el
miembro van detras de la **misma** guarda de version). Documentado como
**D40**.

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D40**: el kernel rellena el contexto de la notificacion con el layout del
  **nivel de SDK de la API** (`NTDDI_WS08` = `NTDDI_WIN7`), que **incluye**
  `ProcNumber`, aunque la estructura que ve el propio kernel (compilado con
  `_WIN32_WINNT=0x502`) no lo tenga.
- **D41**: este kernel **no tiene processor hot-add**: el aviso de un
  procesador **nuevo** (la pareja `KeProcessorAddStartNotify` /
  `KeProcessorAddCompleteNotify` fuera del camino del registro) **no llega
  nunca**.
- **D42**: `KeDeregisterProcessorChangeCallback` con un handle que no es del
  kernel (o `NULL`) **no hace nada**: ni excepcion, ni estado, ni crash.
- **D43**: el handle es **la propia entrada del registro** (el puntero a su
  `LIST_ENTRY`), reservada en el pool no paginado y liberada al deregistrar.

### 7.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeProcessorChangeCallback_drv.c` hace las
comprobaciones en modo kernel (**42 checks, 0 fallos**), y la parte de modo
usuario comprueba que el driver se carga:

- registrar un callback **sin** `KE_PROCESSOR_CHANGE_ADD_EXISTING` devuelve un
  handle **no nulo** y el callback **no** se llama;
- registrar un callback **con** `KE_PROCESSOR_CHANGE_ADD_EXISTING` devuelve un
  handle no nulo y el callback **se llama una vez por cada procesador activo**
  en cada una de las dos rondas: una de `KeProcessorAddStartNotify` y otra de
  `KeProcessorAddCompleteNotify`;
- el contexto de cada notificacion es coherente: `ProcNumber.Group == 0`,
  `ProcNumber.Number` dentro de rango, `NtNumber` coherente con
  `ProcNumber.Number`, `Status` de exito y `State` de los de "procesador
  anadido";
- **el conjunto** de procesadores notificados es igual al de los procesadores
  **activos** del kernel, y la primera notificacion de "completo" llega
  **despues** de todas las de "empieza" (las dos rondas son separadas);
- el **contexto** que devuelve el llamador es el mismo que recibe el callback
  (el driver lo comprueba sin desreferenciar ningun puntero desconocido: el
  contexto se identifica con una tabla de estados conocidos);
- **deregistrar** el handle quita el callback: despues de deregistrar, un
  nuevo registro con `KE_PROCESSOR_CHANGE_ADD_EXISTING` **no** invoca al
  callback antiguo;
- deregistrar un handle invalido (`NULL`, un puntero de pila, `0x12345678`) **no**
  da fallo ni excepcion, y deregistrar dos veces el mismo handle **no** da
  fallo;
- registrar con `CallbackFunction == NULL` **falla** (devuelve `NULL`);
- el camino de **fallo**: si el callback informa de un error en una
  notificacion de "empieza", el kernel **para la primera ronda** y avisa con
  `KeProcessorAddFailureNotify` a los procesadores **ya notificados**,
  **excluyendo** el que informo del error (ni una sola notificacion de
  "completo").

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene las dos funciones. El nombre de la suite ademas
esta en la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_PROCESSOR_CHANGE_CALLBACK_TEST`, que solo se define en ese mismo caso:
en la build de 5.2 el test no existe, ni en el binario ni en el arnes.

**Nota sobre el orden de la lista manual**: el criterio de aceptacion de la
rebanada decia que la entrada iba "despues de `KeProcessorGroup`" y en la
misma frase que `"KeProcessorC" < "KeProcessorG"`, que dice lo contrario. El
orden de la lista manual es por `strcmp` (`ListTests()` la mezcla con la lista
del driver usando `CompareTestNames()`), asi que la entrada va **antes** de
`KeProcessorGroup`, que es lo que impone el `strcmp`. La suite queda entre
`KeLogicalProcessorRelationship` y `KeProcessorGroup`.

### 7.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. Las dos funciones existen en `ntoskrnl/ke/processor.c` y se exportan con
   `-version=0x600+`: **dos** entradas nuevas en el `.def` de la build de 0x600
   y **cero** en el de 0x502 (el conjunto de exports de 5.2 no cambia). Los dos
   prototipos llevan `NTKERNELAPI`.
4. La suite propia `KeProcessorChangeCallback` da **0 fallos**.
5. Regresion `0x600`: **85 suites** (84 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 7.6 Commit

| Hash | Commit |
| --- | --- |
| `957f4b110a9` | `[NT6] Implementa los avisos de processor hot-add del kernel` (E6.6, codigo) |
| `a29bc6b4b18` | `[NT6] Documenta la rebanada de avisos de processor hot-add` (E6.6, documentacion) |

### 7.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeDeregisterProcessorChangeCallback` (ord 564, `@4`) y `KeRegisterProcessorChangeCallback` (ord 652, `@12`). `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Regresion 0x600 | **85 suites / 8382 checks**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts** del heap del SCM. La suite nueva `KeProcessorChangeCallback` da **42 checks / 0 fallos**; `KeLogicalProcessorRelationship` 111/0, `KeProcessorNode` 23/0, `KeThreadAffinity` 22/0, `KeProcessorGroup` 22/0, `KeProcessorNumber` 14/0. Los fallos son los de la linea base: **27** en la corrida `/tmp/opencode/e66run3/reg.json` y **28** en la final sobre el arbol ya commiteado (`/tmp/opencode/e66run4/reg.json`), que son los 27 de siempre mas el **condicional** de `LockServiceDatabase` (`*lpLockStatus->lpLockOwner`), ya documentado en el handoff |
| Regresion 0x502 | **70 suites / 7796 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts**, y la suite nueva **no existe** (como exige el criterio). Los 27 fallos son los de la linea base (`/tmp/opencode/e66run502/reg.json`). Los 7796 checks son 7 menos que los 7803 de la linea base porque el flake de `SetConsoleWindowInfo` (0 a 10 fallos) dio 0 fallos en esta corrida |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, 126.0 s, version 6.0) |

### 7.8 La trampa del contexto de 12 bytes

El punto que mas dejo para pensar es el **layout del contexto de la
notificacion**. `KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT` esta en
`sdk/include/xdk/ketypes.h:410`, y su miembro `ProcNumber` esta detras de
`#if (NTDDI_VERSION >= NTDDI_WIN7)`. El kernel se compila con
`_WIN32_WINNT=0x502`, asi que **el kernel ve una estructura de 12 bytes**; el
driver de la suite se compila con `_WIN32_WINNT=0x601`, asi que **ve una de
16**. Si el kernel rellenara la suya, el driver leeria `ProcNumber` de la
memoria de mas y leeria basura.

La solucion (D40) es que el kernel rellene **su propio layout de 16 bytes**
(`KI_PROCESSOR_CHANGE_NOTIFY_CONTEXT`, en `ntoskrnl/ke/processor.c`), que
incluye `ProcNumber`, y le pase ese puntero. Es lo que corresponde, porque el
prototipo de la API y el miembro `ProcNumber` estan detras de la **misma**
guarda de version (`NTDDI_VERSION >= NTDDI_WS08` y `>= NTDDI_WIN7`, las dos
`0x06010000`): cualquier llamante que pueda llamar a la API espera la
estructura de 16 bytes. El driver **comprueba** el layout con `C_ASSERT`
(`sizeof == 16` y `ProcNumber` en el offset 12), de modo que un cambio en las
cabeceras rompe la suite en vez de producir un fallo silencioso.

El mismo bloqueo del E6.5 se repite aqui: **el kernel no ve el prototipo** de
las dos funciones (estan en el bloque de `kefuncs.h` de Windows 7), asi que la
definicion compila sin el y el compilador **no comprueba los tipos**. Las
**estructuras**, en cambio, si se ven (`ketypes.h` lo incluyen
`ntifs.template.h:1111` y `wdm.template.h:246`), y por eso el kernel si puede
usar `KE_PROCESSOR_CHANGE_NOTIFY_STATE`,
`PROCESSOR_CALLBACK_FUNCTION` y `KE_PROCESSOR_CHANGE_ADD_EXISTING`.

### 7.9 El sintoma del heap del SCM se comio dos de las tres corridas

Las dos primeras regresiones de 0x600 de esta rebanada **no llegaron a
terminar**, por el sintoma del heap del SCM ya documentado en `HANDOFF-AI.md`
(secciones 4.13, 4.14 y 4.16), que sale en ~1 de cada 5 corridas:

- Corrida `/tmp/opencode/e66run`: se quedo parada en la suite
  `LockServiceDatabase` con `*** Assertion failed:
  RtlTestBit(&Heap->FreeHintBitmap, HintIndex)`
  (`sdk/lib/rtl/heap.c:519`); 55 de 59 suites lanzadas.
- Corrida `/tmp/opencode/e66run2`: el mismo asercion, pero mas tarde (en el
  spooler, dentro de un *work item* de E/S). El invitado seguio vivo y las 88
  suites se lanzaron, pero **todas las de kmtest se quedaron sin resumen**:
  los drivers ya no se instalaban, porque el SCM era el que estaba roto. La
  corrida dio 36 fallos (los 27 de la linea base mas los de las suites que
  quedaron sin resumen).

La tercera corrida (`/tmp/opencode/e66run3`) paso entera, con **0 asserts** y
los numeros de la seccion 7.7.

El detalle util de la segunda corrida: **el sintoma del SCM no se limita a la
suite en la que sale**. El asercion del heap del spooler dejo al SCM
inservible, asi que las suites de kmtest que van **despues** (los drivers se
instalan como servicios del SCM) se quedaron **sin resumen** y el arnes las
cuenta como perdidas. Un "missing" de las suites de `ke` **no** es
obligatoriamente un fallo de la rebanada: hay que mirar el asercion del heap
en el log de serie antes de culpar al codigo.

## 8. Rebanada E6.7: el DPC dirigido a un procesador concreto

### 8.1 Por que esta rebanada

Con E6.1 a E6.6 el kernel sabe **preguntar** por los procesadores (numeracion,
grupos, afinidad por hilo, nodos y relaciones) y **avisar** de que el conjunto
de procesadores ha cambiado (los callbacks de hot-add). Faltaba la otra forma
que tiene un driver de decir "esto corre en el procesador N": el **DPC
dirigido**.

Windows lo hace con `KeSetTargetProcessorDpcEx`, la variante de Windows 7 de
la API que fija **a que procesador** se encola un DPC. A diferencia de la
legacy (`KeSetTargetProcessorDpc`, que ya esta en el kernel desde hace
tiempo), la variante `Ex` acepta un `PROCESSOR_NUMBER` (grupo y numero) en vez
de un numero suelto y **devuelve un estado**, asi que puede informar de que la
peticion no se puede satisfacer.

En el arbol estaba **declarada** (`sdk/include/xdk/kefuncs.h:1278`, en el
bloque `_WDMDDK_` bajo `#if (NTDDI_VERSION >= NTDDI_WIN7)`), con `NTKERNELAPI`
**puesto**, y **sin implementar en ninguna parte**: no estaba en el kernel, no
estaba en la biblioteca estatica `sdk/lib/drivers/ntoskrnl_vista/` y **ningun**
fichero del arbol la llamaba. Asi que es una API **nueva** del kernel.

### 8.2 Que se implementa

**Kernel**

1. `KeSetTargetProcessorDpcEx()` en `ntoskrnl/ke/dpc.c`, al lado de la legacy
   `KeSetTargetProcessorDpc()`, con la que comparte el mecanismo.
2. La exportacion en `ntoskrnl/ntoskrnl.spec`, en su sitio alfabetico, con
   `-version=0x600+`: `KeSetTargetProcessorDpcEx(ptr ptr)`.

**Pruebas**

3. Una suite propia `KeTargetProcessorDpc` con el patron de los drivers en
   modo kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver hace
   las comprobaciones en modo kernel y la parte de modo usuario solo carga el
   driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

**Lo que NO se toca**

4. `sdk/include/xdk/kefuncs.h`: el prototipo **ya** tiene `NTKERNELAPI` y su
   firma **no** cambia.
5. La estructura `KDPC` ni el despacho de los DPC: el mecanismo de ReactOS (el
   campo `Number`) ya es el que hace falta.
6. La legacy `KeSetTargetProcessorDpc()`: ni su firma ni su comportamiento.

### 8.3 La semantica y sus desviaciones

#### El DPC dirigido

- `KeSetTargetProcessorDpcEx(Dpc, ProcNumber)` **fija el procesador destino**
  del DPC y devuelve `STATUS_SUCCESS`.
- El **grupo** tiene que ser el **0**: este kernel **no tiene grupos de
  procesadores** (D23), asi que un `Group != 0` se **rechaza sin
  excepciones** con `STATUS_INVALID_PARAMETER` (**D44**), con el mismo criterio
  que D29 y D31: la funcion devuelve `NTSTATUS`, asi que puede informar del
  error, y una excepcion en el kernel acabaria en un bugcheck del invitado.
- El **numero** tiene que ser el de un **procesador activo**: su bit tiene que
  estar puesto en `KeActiveProcessors`. Un procesador apagado no puede
  ejecutar un DPC, asi que se rechaza con `STATUS_INVALID_PARAMETER`
  (**D46**). La comprobacion se hace con la mascara de los activos, no con
  `MAXIMUM_PROCESSORS`.
- `ProcNumber == NULL` se rechaza con `STATUS_INVALID_PARAMETER`, y `Dpc ==
  NULL` tambien (**D45**).
- El efecto es **exactamente** el de la legacy: `Dpc->Number =
  ProcNumber->Number + MAXIMUM_PROCESSORS`. Un rechazo **no toca** el DPC: su
  numero se queda como el llamante lo dejo.
- La legacy `KeSetTargetProcessorDpc()` **no cambia**: sigue fijando el
  procesador por su numero y sin comprobar nada (es la API anterior).

#### El mecanismo: el campo `Number`

El mecanismo del DPC dirigido de ReactOS es el campo `Number` de la `KDPC`: un
DPC dirigido lleva `Dpc->Number >= MAXIMUM_PROCESSORS`, y el numero real del
procesador es `Dpc->Number - MAXIMUM_PROCESSORS` (el indice en
`KiProcessorBlock`, que en este kernel con un solo grupo coincide con el numero
de procesador). Lo comprueba la cola de DPC (`ntoskrnl/ke/dpc.c:741`) y las
colas de temporizador (`:198` y `:410`): si el DPC no llega a su procesador, no
se ejecuta. Por eso **no** hay que tocar ni la estructura `KDPC` ni el
despacho.

El despacho tiene un `ASSERT(Prcb == CurrentPrcb)` de sanity
(`ntoskrnl/ke/dpc.c:752`), pero **esta desactivado** en `dpc.c` (`#define
NDEBUG` antes de `#include <debug.h>`), asi que encolar un DPC dirigido a otro
procesador desde el actual **no** bugchequea: la cola inserta en la cola del
PRCB destino y, si hace falta, manda el IPI (`ntoskrnl/ke/dpc.c:859`).

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D44**: el **grupo** del `PROCESSOR_NUMBER` tiene que ser el **0**: este
  kernel no tiene grupos de procesadores (D23), asi que un `Group != 0` se
  rechaza con `STATUS_INVALID_PARAMETER` sin excepciones y sin `ASSERT` (un
  `if` normal).
- **D45**: un `Dpc == NULL` se rechaza con `STATUS_INVALID_PARAMETER` en vez
  de tocar memoria nula: la funcion devuelve `NTSTATUS`, asi que puede
  informar del error, y una excepcion en el kernel acabaria en un bugcheck del
  invitado (mismo criterio que D29, D31 y D42).
- **D46**: el **numero** del procesador tiene que ser el de un procesador
  **activo** (su bit tiene que estar puesto en `KeActiveProcessors`): un
  procesador apagado no puede ejecutar un DPC, asi que en ese caso el rechazo
  es con `STATUS_INVALID_PARAMETER`.

### 8.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeTargetProcessorDpc_drv.c` hace las
comprobaciones en modo kernel (**24 checks, 0 fallos**), y la parte de modo
usuario comprueba que el driver se carga:

- un `PROCESSOR_NUMBER` valido (grupo 0 y el numero de un procesador activo)
  devuelve `STATUS_SUCCESS`, y el numero del DPC es el del mecanismo de
  ReactOS (`el numero + MAXIMUM_PROCESSORS`);
- el DPC **se ejecuta en el procesador pedido**: el callback del DPC
  comprueba con `KeGetCurrentProcessorNumberEx()` que corre en el numero que
  se le pidio;
- un `Group != 0` devuelve `STATUS_INVALID_PARAMETER` **sin excepciones** (la
  llamada va dentro de un `_SEH2_TRY`) y **sin `ASSERT`**, y el DPC se queda
  exactamente como estaba;
- un numero de procesador **fuera de rango** (`MAXIMUM_PROCESSORS` y `0xFF`) y
  un numero de un procesador **apagado** devuelven `STATUS_INVALID_PARAMETER`, y
  tampoco tocan el DPC;
- `ProcNumber == NULL` y `Dpc == NULL` devuelven `STATUS_INVALID_PARAMETER`;
- la legacy `KeSetTargetProcessorDpc()` **sigue funcionando** igual que antes:
  el DPC se ejecuta en el procesador pedido.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene la funcion. El nombre de la suite ademas esta en
la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_TARGET_PROCESSOR_DPC_TEST`, que solo se define en ese mismo caso: en la
build de 5.2 el test no existe, ni en el binario ni en el arnes. La entrada
va **entre** `KeProcessorNumber` y `KeThreadAffinity`, que es lo que impone el
`strcmp` del array manual ("KeP" < "KeT" y "KeTa" < "KeTh").

**Lo que el entorno no deja ver**: el invitado de la regresion arranca con **un
solo procesador** ("1 System Processor" en el log de serie y
`NUMBER_OF_PROCESSORS=1`), asi que **no hay ningun otro procesador activo** al
que enviar un DPC. La parte de la prueba que manda el DPC a **otro**
procesador se **salta** (`skip`), y la corrida da 24 checks, 0 fallos y 2
saltados. Lo que si se verifica es el contrato completo sobre el procesador
que existe: el DPC se ejecuta en el procesador pedido, el numero del DPC es el
del mecanismo de ReactOS, y los cuatro rechazos.

### 8.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. La funcion existe en `ntoskrnl/ke/dpc.c` y se exporta con
   `-version=0x600+`: **una** entrada nueva en el `.def` de la build de 0x600 y
   **cero** en el de 0x502 (el conjunto de exports de 5.2 no cambia). El
   prototipo **ya** lleva `NTKERNELAPI` y no se toca.
4. La suite propia `KeTargetProcessorDpc` da **0 fallos**.
5. Regresion `0x600`: **86 suites** (85 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 8.6 Commit

| Hash | Commit |
| --- | --- |
| `33b704cf66e` | `[NT6] Implementa el DPC dirigido a un procesador concreto del kernel` (E6.7, codigo) |

### 8.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeSetTargetProcessorDpcEx` (ord 693, `@8`), **una** entrada nueva. `ntoskrnl.def` de 0x502: **0** ocurrencias de la variante `Ex` |
| Regresion 0x600 | **86 suites / 8406 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts** del heap del SCM (`/tmp/opencode/e67run/reg.json`). La suite nueva `KeTargetProcessorDpc` da **24 checks / 0 fallos** (2 saltados, el envio a otro procesador); `KeProcessorChangeCallback` 42/0, `KeLogicalProcessorRelationship` 111/0, `KeProcessorNode` 23/0, `KeThreadAffinity` 22/0, `KeProcessorGroup` 22/0, `KeProcessorNumber` 14/0. Los 27 fallos son **exactamente** los de la linea base: las mismas 9 suites con los mismos recuentos que en `/tmp/opencode/e66run3/reg.json` |
| Regresion 0x502 | **70 suites / 7796 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts**, y la suite nueva **no existe** (como exige el criterio) (`/tmp/opencode/e67run502/reg.json`) |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, 105.9 s, version 6.0) |

### 8.8 Las trampas de esta rebanada

- **El prototipo no se ve desde el kernel, pero las estructuras si.** La
  funcion esta en el bloque `#if (NTDDI_VERSION >= NTDDI_WIN7)` de
  `kefuncs.h` y el kernel se compila con `_WIN32_WINNT=0x502`, asi que **el
  kernel no ve el prototipo**: la definicion compila sin el y el compilador
  **no comprueba los tipos**. Las **estructuras** (`KDPC` y
  `PROCESSOR_NUMBER`) si se ven, porque `ketypes.h` lo incluyen
  `ntifs.template.h:1111` y `wdm.template.h:246` y no estan detras de ninguna
  guarda de version. El driver de la suite, en cambio, se compila con
  `_WIN32_WINNT=0x601` y **si** ve el prototipo.
- **El prototipo ya tenia `NTKERNELAPI`**, a diferencia de los de E6.6: no hay
  que tocar `sdk/include/xdk/kefuncs.h`.
- **El `ASSERT(Prcb == CurrentPrcb)` del despacho esta desactivado** en
  `dpc.c` (`#define NDEBUG` antes de `#include <debug.h>`), de modo que
  encolar un DPC dirigido a otro procesador no bugchequea. Si alguna vez se
  activase, ese `ASSERT` habria que cambiarlo: el enrutado de la cola es lo
  que garantiza que el DPC llegue a su procesador, no la funcion.
- **El unico mecanismo de DPC dirigido del arbol es el campo `Number`**: no
  hay que tocar la estructura `KDPC` ni el despacho.
- **El invitado de la regresion es monoprocessor**: el log de serie dice "1
  System Processor" y `NUMBER_OF_PROCESSORS=1`, asi que el caso del DPC
  enviado a **otro** procesador no se puede ver en el arnes. La suite lo
  salta en vez de fingir que lo ha comprobado.
- `spec2def` **no soporta `short`**: aqui los dos argumentos son punteros, asi
  que no hay problema (`ptr ptr`).
- `PROCESSOR_NUMBER.Number` es un `UCHAR` y `MAXIMUM_PROCESSORS` es 32 en
  x86, asi que el numero del DPC (el numero del procesador mas
  `MAXIMUM_PROCESSORS`) cabe en el `USHORT` del campo `Number`.
- `KeGetCurrentProcessorNumber()` esta obsoleto a partir de `NTDDI_WIN7`: para
  el numero del procesador actual usa `KeGetCurrentPrcb()->Number` o
  `KeGetCurrentProcessorNumberEx()`.
- `UINT` no existe en modo kernel: en el driver se usa `ok_eq_int` con casts a
  `INT`.
- `boot/bootdata/livecd/nt6regtest.cmd` tiene finales de linea **CRLF**: se
  edita con un script que escriba `\r\n`.

## 9. Rebanada E6.8: el estado extendido de los registros

### 9.1 Por que esta rebanada

Con E6.1 a E6.7 el kernel sabe **preguntar** por los procesadores (numeracion,
grupos, afinidad por hilo, nodos y relaciones), **avisar** de que el conjunto
de procesadores ha cambiado (los callbacks de hot-add) y **dirigir** trabajo a
un procesador concreto (el DPC dirigido). Faltaba la ultima pareja de la
familia: la que **guarda y devuelve el estado de los registros** del
procesador (el estado de coma flotante y de SIMD) para que un driver pueda
usarlo **fuera** de una rutina de conmutacion de contexto.

Windows lo hace con `KeSaveExtendedProcessorState` y
`KeRestoreExtendedProcessorState`, dos APIs de **Windows 7** (estan en el
bloque `#if (NTDDI_VERSION >= NTDDI_WIN7)` de `sdk/include/xdk/kefuncs.h`, con
`NTKERNELAPI` **puesto**). En el arbol estaban **declaradas y sin implementar
en ninguna parte**: no estaban en el kernel, no estaban en la biblioteca
estatica `sdk/lib/drivers/ntoskrnl_vista/ke.c` y **ningun** fichero del arbol
las llamaba. Asi que son APIs **nuevas** del kernel.

La dificultad de esta rebanada es que la API de Windows usa **XSAVE**, la
instruccion que guarda el estado extendido de todos los registros (YMM,
ZMM, MPX...) en un area con una cabecera. **Este kernel no implementa XSAVE**:
en amd64 solo lo *detecta* y lo *configura* (`ntoskrnl/ke/amd64/xstate.c`, y
`ntoskrnl/ke/amd64/kiinit.c:213-217` que activa `CR4.OSXSAVE`), y en i386 no
hay ni siquiera eso (`ntoskrnl/ke/i386/cpu.c:271` solo mira el bit de CPUID).
La rebanada, pues, implementa el **estado legacy** (el x87 y el SSE, que es lo
que `FXSAVE` y `FXRSTOR` guardan) y **rechaza con honestidad** lo demas.

### 9.2 Que se implementa

**Kernel**

1. `KeSaveExtendedProcessorState()` y `KeRestoreExtendedProcessorState()` en
   `ntoskrnl/ke/processor.c`, con dos auxiliares privados
   (`KiSaveLegacyProcessorState()` y `KiRestoreLegacyProcessorState()`) que
   dan la instruccion que toca a cada arquitectura: `Ke386SaveFpuState()` /
   `Ke386RestoreFpuState()` en x86 (que eligen entre `FXSAVE` y `FNSAVE`
   segun `KeI386FxsrPresent`) y `_fxsave64()` / `_fxrstor64()` en x64.
2. La etiqueta del pool `TAG_XSTATE_SAVE` (`'sXtS'`) en
   `ntoskrnl/include/internal/tag.h`.
3. Las dos exportaciones en `ntoskrnl/ntoskrnl.spec`, en su sitio
   alfabetico, con `-version=0x600+`: `KeSaveExtendedProcessorState(long long
   ptr)` y `KeRestoreExtendedProcessorState(ptr)`.

**Pruebas**

4. Una suite propia `KeExtendedProcessorState` con el patron de los drivers
   en modo kernel de kmtest (`modules/rostests/kmtests/ntos_ke/`): el driver
   hace las comprobaciones en modo kernel y la parte de modo usuario solo
   carga el driver. El alta en el arnes esta en
   `boot/bootdata/livecd/nt6regtest.cmd`.

**Lo que NO se toca**

5. `sdk/include/xdk/kefuncs.h`: los dos prototipos **ya** tienen `NTKERNELAPI`
   y sus firmas **no** cambian.
6. `ntoskrnl/ke/amd64/xstate.c`: la **configuracion** del XSTATE (la
   deteccion de caracteristicas) no se toca. Lo que se implementa aqui es el
   guardado del estado de un hilo, que es otra cosa.
7. La maquinaria de `KeSaveFloatingPointState()` / `KeRestoreFloatingPointState()`
   y la contabilidad NPX del hilo (`NpxThread`, `NpxState`, `NpxIrql`): las
   dos APIs nuevas **no** tocan la propiedad del FPU, solo hacen una copia del
   estado (ver 9.3).

### 9.3 La semantica y sus desviaciones

#### Guardar el estado extendido

- `KeSaveExtendedProcessorState(Mask, XStateSave)` **guarda** el estado de los
  registros que pide la mascara `Mask` y devuelve `STATUS_SUCCESS`.
- `XStateSave == NULL` se rechaza con `STATUS_INVALID_PARAMETER`, **sin
  excepciones y sin `ASSERT`** (un `if` normal; mismo criterio que D29, D31,
  D42 y D45: la funcion devuelve `NTSTATUS`, asi que puede informar del error,
  y una excepcion en el kernel acabaria en un bugcheck del invitado). Esta
  comprobacion va **antes** que la de la mascara (**D47**), asi que una
  llamada con mascara 0 y puntero nulo tambien se rechaza.
- El contexto que se rellena **se limpia antes de nada**: si el guardado
  falla, el contexto queda en el estado "no hay nada que restaurar", de modo
  que un `KeRestoreExtendedProcessorState()` posterior del mismo contexto no
  toque memoria sin initializing.
- `Mask == 0` devuelve `STATUS_SUCCESS` **sin hacer nada**: no hay estado que
  guardar.
- `Mask` con alguna caracteristica **fuera de la legacy** (cualquier bit
  distinto del 0 -x87- y del 1 -SSE-) devuelve **`STATUS_NOT_SUPPORTED`**
  (**D48**): este kernel **no implementa XSAVE** para AVX, MPX o AVX-512. Es
  una desviacion **honesta**: la funcion informa de lo que no puede hacer, en
  vez de fingir que ha guardado el estado.
- `Mask` legacy (`XSTATE_MASK_LEGACY`, los bits 0 y 1) devuelve
  `STATUS_SUCCESS`: se guarda el estado x87 + SSE con `FXSAVE` en un area
  alineada a 16 bytes (el pool solo garantiza 8) y se rellena el
  `XSTATE_CONTEXT` del `XSTATE_SAVE` (la mascara, la longitud y el puntero al
  area). El area sale de memoria **no paginada**.
- Si la maquina **no tiene FPU** (`KeI386NpxPresent == 0`), no hay estado que
  guardar: se devuelve `STATUS_NOT_SUPPORTED` y la prueba se salta el round
  trip.
- IRQL: hasta `DISPATCH_LEVEL`, como `KeSaveFloatingPointState`. La copia del
  estado **deshabilita las interrupciones** (`KfRaiseIrql(DISPATCH_LEVEL)`
  alrededor de la instruccion): `FXSAVE` **no es atomica**, asi que una
  interrupcion en mitad de la copia dejaria un estado que es una mezcla de dos.
  Es el mismo criterio que el del arbol en `ntoskrnl/ke/i386/thrdini.c:452`
  ("ISRs can change FPU state, so disable interrupts while checking") y el de
  `KeSaveFloatingPointState()`, que tambien deshabilita las interrupciones
  mientras copia el estado.

#### Devolver el estado extendido

- `KeRestoreExtendedProcessorState(XStateSave)` **restaura** el estado guardado
  con `FXRSTOR` y **libera** el area que el kernel reservo.
- `XStateSave == NULL` **no hace nada**: la funcion devuelve `VOID`, asi que
  no puede informar del error (mismo criterio que D29 y D31: rechazo
  silencioso, sin excepciones y sin `ASSERT`).
- Si el contexto guardado **no** es legacy (porque el estado guardado no es de
  este kernel), **no hace nada**: no hay nada que restaurar con `FXRSTOR`, y no
  se libera nada que no sea nuestro (**D49**).
- Un contexto **ajeno** (uno que el kernel no guardo) tambien se ignora: el
  area tiene que ser **exactamente** la que el kernel reservo (se comprueba
  que el puntero es el que sale de alinear la reserva) y la reserva tiene que
  llevar el **valor magico** que el kernel escribe en su primer `ULONG`. Sin
  esas dos comprobaciones, un `XSTATE_CONTEXT` fabricated por el llamante
  haria que el kernel liberase un puntero arbitrario.
- Despues de restaurar, el contexto se **limpia** (mascara 0, longitud 0, area
  y buffer nulos), para que un segundo `KeRestoreExtendedProcessorState` del
  mismo contexto no libere dos veces la misma area (**D49**).

#### El round trip tiene que ser real

La prueba no puede conformarse con "devuelve `STATUS_SUCCESS`": tiene que
comprobar que el estado vuelve. El camino: guardar el estado, **cambiar** un
registro de coma flotante, restaurar y comprobar que el **valor original**
vuelve. Ojo con los registros que use el compilador: se usa la **pila x87**
(`ST0`) con codigo en linea, que es el registro que el codigo generado del
test no toca (el test no declara ningun `double` en C), y se comprueba
**ademas** que el valor cambiado se ve antes de restaurar, para que la prueba
no sea vacua.

El `FXSAVE` guarda el x87 y el SSE **juntos** y en el **formato del FXSAVE**
(los registros x87 en huecos de 10 bytes), no en el formato del XSAVE (huecos
de 16 bytes y una cabecera de 64 bytes). La cabecera del area se deja a cero,
porque este kernel no implementa XSAVE (**D50**).

Las desviaciones respecto de Windows quedan anotadas en
`MATRIZ-SOPORTE.md`:

- **D47**: `XStateSave == NULL` se rechaza con `STATUS_INVALID_PARAMETER` en
  `KeSaveExtendedProcessorState`, **antes** de mirar la mascara, asi que una
  llamada con mascara 0 y puntero nulo tambien se rechaza. En
  `KeRestoreExtendedProcessorState` el puntero nulo **no hace nada**: la
  funcion devuelve `VOID`, asi que no puede informar del error, y una
  excepcion en el kernel acabaria en un bugcheck del invitado (mismo criterio
  que D29, D31 y D42).
- **D48**: las caracteristicas **fuera de la legacy** (AVX, MPX, AVX-512,
  AMX...) se rechazan con `STATUS_NOT_SUPPORTED`: este kernel **no implementa
  XSAVE**, solo detecta y configura las caracteristicas en amd64
  (`ntoskrnl/ke/amd64/xstate.c`), y en i386 no hay soporte siquiera. Es una
  desviacion **honesta**: la funcion dice lo que no puede hacer en vez de
  fingir que ha guardado el estado.
- **D49**: el estado legacy se guarda con `FXSAVE`, que guarda **siempre** el
  x87 y el SSE juntos, asi que una mascara con solo uno de los dos bits
  legacy guarda los dos; y el contexto se limpia **despues** de restaurar,
  para que un segundo `KeRestoreExtendedProcessorState` del mismo contexto no
  libere dos veces la misma area. Un contexto que no sea legacy, o cuya area
  no sea la que reservo el kernel, se ignora: no se restaura nada y no se
  libera nada.
- **D50**: el area que recibe el llamador contiene el estado legacy en el
  **formato del FXSAVE** y no en el del XSAVE, porque este kernel no
  implementa la instruccion `XSAVE`; la cabecera del area se deja a cero. El
  contexto **no se puede copiar** (una copia liberaria la misma area dos
  veces) y el estado tiene que restaurarse **en el mismo hilo** que lo
  guardo.

### 9.4 La prueba

`modules/rostests/kmtests/ntos_ke/KeExtendedProcessorState_drv.c` hace las
comprobaciones en modo kernel, y la parte de modo usuario comprueba que el
driver se carga:

- un `XStateSave == NULL` devuelve `STATUS_INVALID_PARAMETER` **sin
  excepciones** (la llamada va dentro de un `_SEH2_TRY`) y **sin `ASSERT`**;
- una mascara fuera de la legacy (`XSTATE_MASK_AVX`, `XSTATE_MASK_AVX512` y la
  union de la legacy con la de AVX) devuelve `STATUS_NOT_SUPPORTED`, tambien
  sin excepciones, y deja el contexto **limpio** (mascara 0, area y buffer
  nulos): un guardado rechazado no deja nada a medias;
- `Mask == 0` devuelve `STATUS_SUCCESS` y deja el contexto **vacio** (mascara
  0, longitud 0, area y buffer nulos), y restaurar ese contexto **no hace
  nada**;
- restaurar con `NULL` **no hace nada y no rompe**;
- un contexto **ajeno** (con la mascara de AVX y un area inventada) se deja
  **intacto**: no se restaura y no se libera;
- la mascara legacy devuelve `STATUS_SUCCESS`, el contexto trae la mascara, la
  longitud y los punteros, el area esta **alineada a 16 bytes** y la reserva
  es del pool del kernel con la etiqueta `TAG_XSTATE_SAVE`;
- el **round trip**: se pone un valor conocido (1.5) en el `ST0` de la pila
  x87 con codigo en linea, se guarda el estado, se **cambia** el valor a 1.0
  (y se **comprueba** que el cambio se ve, para que la prueba no sea vacua),
  se restaura y se comprueba que el **valor original** vuelve;
- el area que reservo el guardado se **libera**: el test lo comprueba con el
  contador de asignaciones del pool que la etiqueta del kernel tiene
  (`ZwQuerySystemInformation(SystemPoolTagInformation)`), que baja a cero
  despues de la restauracion y se queda en cero tras una segunda
  restauracion del mismo contexto.

La suite **solo se compila con el conjunto de exportaciones de Vista**
(`DLL_EXPORT_VERSION GREATER_EQUAL 0x600`), porque es el unico conjunto de
exports del kernel que tiene las dos funciones. El nombre de la suite ademas
esta en la lista manual de tests de modo usuario de kmtest
(`modules/rostests/kmtests/kmtest/testlist.c`), guarded con la definicion
`KMT_KE_EXTENDED_PROCESSOR_STATE_TEST`, que solo se define en ese mismo caso:
en la build de 5.2 el test no existe, ni en el binario ni en el arnes. La
entrada va **despues** de `IoReadWrite` y **antes** de
`KeLogicalProcessorRelationship`, que es lo que impone el `strcmp` del array
manual ("KeE" < "KeL").

**Lo que el entorno no deja ver**: el round trip solo se puede hacer en una
maquina con FPU (`KeI386NpxPresent`), y el test se salta esa parte si no la
hay. El stack del FPU tambien tiene que estar vacio (el test lo comprueba con
`FNSTSW` antes de apilar el valor), para que el valor que se apila no
desborde la pila del FPU.

### 9.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` sin errores.
2. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest` sin errores.
3. Las dos funciones existen en `ntoskrnl/ke/processor.c` y se exportan con
   `-version=0x600+`: **dos** entradas nuevas en el `.def` de la build de 0x600
   y **cero** en el de 0x502 (el conjunto de exports de 5.2 no cambia). Los
   prototipos **ya** llevan `NTKERNELAPI` y no se tocan.
4. La suite propia `KeExtendedProcessorState` da **0 fallos**.
5. Regresion `0x600`: **87 suites** (86 + la nueva), la nueva con 0 fallos,
   `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
   nuevo).
6. Regresion `0x502`: **70 suites**, la suite nueva no existe, **27 fallos**,
   `missing=[]`, `crashed=[]`.
7. Smoke de la `0x600`: `passed: true`.
8. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
   documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
   3.4.

### 9.6 Commit

| Hash | Commit |
| --- | --- |
| `e0038115b4d` | `[NT6] Implementa las primitivas de estado extendido de los registros del kernel` (E6.8, codigo) |

### 9.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| Exports del kernel | `ntoskrnl.def` de 0x600: `KeRestoreExtendedProcessorState` (@671, `@4`) y `KeSaveExtendedProcessorState` (@677, `@12`), **dos** entradas nuevas. `ntoskrnl.def` de 0x502: **0** ocurrencias |
| Regresion 0x600 | **87 suites / 8453 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts** del heap del SCM. La suite nueva `KeExtendedProcessorState` da **47 checks / 0 fallos** (`/tmp/opencode/e6run11/reg.json`). Los 27 fallos son **exactamente** los de la linea base |
| Regresion 0x502 | **70 suites / 7796 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts**, y la suite nueva **no existe** (como exige el criterio) (`/tmp/opencode/e6run502b/reg.json`). Los 27 fallos son los de la linea base |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, version `6.0`, 22.0 s) (`/tmp/opencode/e6smoke/smoke.json`) |

### 9.8 Las trampas de esta rebanada

- **El prototipo no se ve desde el kernel, pero las estructuras si.** Las dos
  funciones estan en el bloque `#if (NTDDI_VERSION >= NTDDI_WIN7)` de
  `kefuncs.h` y el kernel se compila con `_WIN32_WINNT=0x502`, asi que **el
  kernel no ve el prototipo**: la definicion compila sin el y el compilador
  **no comprueba los tipos**. Las **estructuras** (`XSTATE_CONTEXT`,
  `XSTATE_SAVE`, `XSAVE_AREA` y las mascaras) si se ven, porque `ketypes.h` lo
  incluyen `ntifs.template.h:1111` y `wdm.template.h:246` y no estan detras de
  ninguna guarda de version. El driver de la suite, en cambio, se compila con
  `_WIN32_WINNT=0x601` y **si** ve el prototipo (la referencia sale como
  `__imp__KeSaveExtendedProcessorState@12`).
- **`XSTATE_SAVE` es una union en x86**: el miembro util es `XStateContext`
  (el otro es una estructura "dummy" de relleno). No se puede asumir el layout
  de la union: hay que usar el miembro correcto. Comprobado **compilando** con
  las banderas exactas del kernel y del driver: `sizeof(XSTATE_CONTEXT) == 32`,
  `sizeof(XSTATE_SAVE) == 32` y `sizeof(XSAVE_AREA) == 576` en los dos.
- **La mascara `ULONG64` en el `.spec`**: `spec2def` **no soporta `short`**, y
  un `ULONG64` va como `long long` (convencion ya usada por
  `ExAllocatePoolWithTag(long long long long long)`).
- **Un mismo ayudante de la prueba no puede servir para las dos
  validaciones**: el kernel comprueba el puntero **antes** que la mascara
  (D47), asi que un ayudante que pase siempre un puntero nulo solo ve el
  primer rechazo. La primera corrida dio **3 fallos** de la suite
  (`STATUS_INVALID_PARAMETER` en vez de `STATUS_NOT_SUPPORTED`) y el problema
  era **del test**, no del kernel: los dos rechazos (el puntero nulo y la
  mascara no legacy) se comprueban con dos ayudantes separados.
- **El area de FXSAVE tiene que estar alineada a 16 bytes**: el patron del
  arbol (`ntoskrnl/ke/i386/cpu.c:1298-1320`) reserva `sizeof(FX_SAVE_AREA) +
  15` y alinea el puntero, porque el pool solo garantiza alineacion de 8.
  Ademas el puntero **base** de la reserva se guarda aparte (el miembro
  `Buffer` del contexto), porque alinear el puntero y liberar el puntero
  alineado seria liberar memoria que no es la reserva.
- **El pool no garantiza la alineacion de 16 bytes**, y ademas el area que
  se entrega al llamador tiene que ser **exactamente** la que reservo el
  kernel (para que un contexto fabricado no haga que el kernel libere un
  puntero arbitrario): por eso la reserva lleva un **valor magico** en su
  primer `ULONG` y el area se calcula a partir de el.
- **`KeSaveFloatingPointState` deshabilita las interrupciones** (`_disable()`)
  mientras copia el estado, y `ntoskrnl/ke/i386/thrdini.c:452` avisa de que
  "ISRs can change FPU state, so disable interrupts while checking". La copia
  del estado extendido tambien las deshabilita: `FXSAVE` no es atomica.
- **i386 sin FPU**: `KeI386NpxPresent` decide si hay FPU. Si la maquina no lo
  tiene, el guardado devuelve `STATUS_NOT_SUPPORTED` y el test se **salta**
  el round trip y lo dice.
- **El estado flotante del hilo que llama**: si el driver usa registros de
  coma flotante, el compilador puede suponer que estan intactos; se usa el
  patron seguro (el registro `ST0` de la pila x87, tocado solo con codigo en
  linea, y ningun `double` en C) y no se confia en un `double` en una variable
  local. El valor que se apila y el que se lee son **patrones de bits**
  (`ULONG64`), no numeros en C.
- **El driver se compila sin SSE** (`-march=pentium`), asi que el valor se
  mueve con la pila x87 y no con los registros `XMM`.
- `boot/bootdata/livecd/nt6regtest.cmd` tiene finales de linea **CRLF**: se
  edita con un script que escriba `\r\n`.
- Nunca stagear `ntoskrnl/io/iomgr/rwverify.c` (fichero debris **sin
  trackear**): stagear ficheros explicitos, nunca `git add -A`.
- Documentacion **sin tildes** ni caracteres exoticos.

## 10. Rebanada E6.10 (R4a): el path de presentacion display-only de dxgkrnl con modelo de buffers

### 10.1 Por que esta rebanada

El camino de presentacion que hay hoy en `drivers/wddm/dxgkrnl` es el de una
**copia a pantalla**: el kernel rellena un buffer propio con un patron, se lo
entrega al miniport con `DxgkDdiPresentDisplayOnly` y el miniport copia los
pixeles a su framebuffer (`DxgIntVidPnPresent()`, en
`drivers/wddm/dxgkrnl/dxgvidpn.c`). Ese camino **se queda**: es el de
display-only sin compositor, y la suite `DxgkrnlVidPn` lo sigue usando.

Lo que no es el camino de un DWM es **copiar los pixeles**: un compositor
compone una superficie (la memoria con el resultado ya compuesto) y la entrega
para que se presente **por referencia**. Copiar la superficie al framebuffer en
el kernel seria tirar el trabajo del compositor y hacer una copia que nadie
pidio.

Esta es la rebanada **R4a** del plan de graficos (`docs/nt6/WDDM-ROADMAP.md`):
el camino de presentacion display-only con modelo de buffers. **R4b** (E6.11)
es la integracion con el compositor de `win32ss/dwm/milcore`, que es quien
tiene la superficie de redireccion; **R5** (E6.12) es el ownership exclusivo
real y el handover pantalla <-> DWM.

Ademas, la cola de la Etapa 6 (`/home/demox/orch/COLA-E6.md`) nombra cinco
stubs de presentacion (`DxgkDdiPresent`, `InvalidateActiveVidPn`,
`PollDisplayChildren`, `FlipOverlay` y `GetPresentHistory`) que tienen que
dejar de ser no-ops **o** quedar documentados como tales, con el motivo. En
Windows, `DxgkDdiPresent` es el DDI de un miniport **con GPU**: el kernel le
entrega un comando de presentacion con la superficie de origen y la de
destino. Aqui no hay GPU, asi que el DDI de Windows no se puede usar tal cual:
el `DXGKARG_PRESENT` **no esta definido** en el SDK de este arbol (solo
declarado, en `sdk/include/ddk/d3dkmddi.h`), y su contrato es el de un
miniport con GPU.

### 10.2 Que se implementa

**SDK**

1. La estructura `DXGKARG_PRESENT_SURFACE` y el puntero de funcion
   `DXGKDDI_PRESENTSURFACE` en `sdk/include/ddk/d3dkmddi.h`, dentro del bloque
   de extension de ReactOS (`DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WIN8`).
   La estructura lleva `VidPnSourceId`, `pSurface`, `Width`, `Height`,
   `BytesPerPixel`, `Pitch`, `SourceRect` y `TargetRect`.
2. El campo `DxgkDdiPresentSurface` en `DRIVER_INITIALIZATION_DATA` y en
   `KMDDOD_INITIALIZATION_DATA` (`sdk/include/ddk/dispmprt.h`), y su mapeo
   campo a campo en `sdk/lib/drivers/rddm/displib/Dxgk.c`.

**Kernel (`drivers/wddm/dxgkrnl`)**

3. El modulo nuevo `dxgpresent.c`, con `DxgIntPresentSurface()` (el camino con
   modelo de buffers) y `DxgIntVidPnInvalidate()` (el re-commit del VidPn
   activo). El kernel **no copia los pixeles**: no hay ni un `RtlCopyMemory` de
   la superficie en el camino nuevo.
4. `DxgIntPresent()` (en `wddminterface.c`) reparte: con `hSource != 0` va al
   camino nuevo; con `hSource == 0` va al camino legacy (`DxgIntVidPnPresent`),
   que es el que usa la suite `DxgkrnlVidPn`.
5. Los cuatro stubs de presentacion dejan de ser no-ops:
   `DxgIntInvalidateActiveVidPn()` (vuelve a commitear el VidPn activo),
   `DxgIntPollDisplayChildren()` (contesta `STATUS_SUCCESS`: este adaptador
   display-only no tiene display children que puedan cambiar),
   `DxgIntFlipOverlay()` y `DxgIntGetPresentHistory()` (contestan
   `STATUS_NOT_SUPPORTED`, con el motivo en el codigo y en la matriz).
6. `DxgIntVidPnFindSource()`, `DxgIntVidPnLockAcquire()`,
   `DxgIntVidPnLockRelease()` y `DxgIntAllocationFind()` dejan de ser
   estaticos: los necesita el modulo nuevo. El typedef local
   `DXGKRNL_VIDPN_LOCKSTATE` desaparece: es el mismo `DXGKRNL_LOCKSTATE` del
   arbol.

**Miniport (`win32ss/drivers/displays/wddm_dod`)**

7. `DxgkDdiPresentSurface()`: valida la llamada (superficie no nula, bytes por
   pixel que cuadran con el display, pitch suficiente) y **registra** la
   superficie, su geometria, su pitch y los dos rectangulos en su contexto, que
   salen por los datos privados. La superficie es memoria del usuario:
   escanearla en modo kernel seria un fallo, asi que el miniport no la toca.

**Pruebas**

8. La suite propia `DxgkrnlPresentSurface` (apitest, 34 checks), en
   `modules/rostests/apitests/dxgkrnl/DxgkrnlPresentSurface.c`, con su alta en
   `CMakeLists.txt`, en `testlist.c` y en
   `boot/bootdata/livecd/nt6regtest.cmd` (CRLF), guardada por `if exist
   "%WINDIR%\system32\drivers\wddm_dod.sys"`.

### 10.3 La semantica y sus desviaciones

| Llamada | Que hace en esta rebanada |
| --- | --- |
| `D3DKMTPresent` con `hSource != 0` (hay una superficie) | **Camino nuevo**: el kernel valida la superficie (que sea una allocation de este device y de este proceso), que su tamano vale para el modo de la fuente y que los rectangulos estan dentro, y llama al DDI nuevo del miniport con la superficie **por referencia**. No se copia nada |
| `D3DKMTPresent` con `hSource == 0` | **Camino legacy**: el de siempre (`DxgIntVidPnPresent`, la copia a pantalla del miniport). La suite `DxgkrnlVidPn` sigue usando ese camino |
| `D3DKMTInvalidateActiveVidPn` | **Implementado**: vuelve a commitear el VidPn activo, asi que el miniport ve un commit nuevo |
| `D3DKMTPollDisplayChildren` | **Implementado**: `STATUS_SUCCESS`. Este adaptador display-only no tiene display children que puedan cambiar, asi que el sondeo no encuentra nada |
| `D3DKMTFlipOverlay` | `STATUS_NOT_SUPPORTED` explicito (no hay overlays: `D3DKMTCreateOverlay` sigue sin implementarse) |
| `D3DKMTGetPresentHistory` | `STATUS_NOT_SUPPORTED` explicito (no hay modelo de flip ni compositor, asi que no hay tokens de historico que dar) |

Los errores del camino nuevo tambien son honestos: `STATUS_INVALID_HANDLE`
para una superficie que no es una allocation de este device,
`STATUS_INVALID_PARAMETER` para un rectangulo fuera de la superficie o del
target y para una allocation demasiado pequena, `STATUS_ACCESS_DENIED` si quien
presenta no es el propietario de la fuente, `STATUS_DEVICE_NOT_READY` si no hay
VidPn commiteado y `STATUS_NOT_SUPPORTED` si el miniport no tiene el DDI de las
superficies.

**D51: el DDI del miniport para la presentacion por superficies es una
extension de ReactOS** (`DxgkDdiPresentSurface` con `DXGKARG_PRESENT_SURFACE`),
no el `DxgkDdiPresent` de Windows. Motivo: `DXGKARG_PRESENT` no esta definida
en el SDK de este arbol (solo declarada) y el `DxgkDdiPresent` de Windows es el
DDI de un miniport con GPU, con un contrato que este miniport display-only no
puede cumplir. La extension conserva el nombre y la idea de Windows sin
inventar un contrato de GPU. **Donde**: `docs/nt6/MATRIZ-SOPORTE.md`, D51.

**D52: el kernel no copia la superficie: se la entrega al miniport por
referencia.** Por eso el miniport **no la escanea** (es memoria de usuario y
tocarla en modo kernel seria un fallo); lo que hace es registrarla. El escaneo
real es trabajo del compositor (E6.11). En Windows, el miniport con GPU recibe
la superficie en un comando de presentacion y la copia a la memoria de video;
la copia la hace el driver, no el kernel, que es justo lo que aqui se
reproduce. **Donde**: `docs/nt6/MATRIZ-SOPORTE.md`, D52.

**D53: `D3DKMTGetPresentHistory` y `D3DKMTFlipOverlay` contestan
`STATUS_NOT_SUPPORTED` en vez de `STATUS_PROCEDURE_NOT_FOUND`.** El estado que
ve el usuario **no cambia**: la emulacion de `gdi32` traduce
`STATUS_PROCEDURE_NOT_FOUND` a `STATUS_NOT_SUPPORTED`, asi que las dos
respuestas le llegan igual. Lo que cambia es que el kernel deja de fingir que
no conoce la llamada: ahora sabe que no hay overlays y que no hay historico, y
lo dice. **Donde**: `docs/nt6/MATRIZ-SOPORTE.md`, D53.

### 10.4 La prueba

La suite `DxgkrnlPresentSurface` (`modules/rostests/apitests/dxgkrnl/DxgkrnlPresentSurface.c`)
comprueba el camino nuevo de punta a punta:

1. Abre el adaptador (`D3DKMTOpenAdapterFromHdc`), crea un device
   (`D3DKMTCreateDevice`) y lee los datos privados del miniport
   (`D3DKMTQueryAdapterInfo`), que son los que dicen que el miniport esta
   cargado de verdad.
2. Crea **la superficie**: una allocation con la memoria del test
   (`D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP` con `pSystemMem` apuntando a
   un buffer estatico de 640x480x4) y toma la propiedad de la fuente 0
   (`D3DKMTSetVidPnSourceOwner` con `D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE`), que
   es lo que commitea el VidPn.
3. Presenta **con superficie** (`D3DKMTPresent` con `hSource` = la allocation y
   `SrcRect` (10,20)-(110,120) y `DstRect` (0,0)-(100,100) explicitos) y
   comprueba, en los datos privados del miniport, que:
   - el **contador de superficies** subio en uno (esto es lo que **falla si el
     DDI no se invoca**);
   - la superficie que recibio el miniport es **la del test** (la misma
     direccion);
   - la **geometria** es la del modo (640x480, 4 bytes por pixel, pitch 2560);
   - los **rectangulos** son los que pidio;
   - el **contador de presents legacy no subio** (el camino nuevo no es el de la
     copia a pantalla).
4. Los casos **negativos**: un `hSource` que no es una allocation da
   `STATUS_INVALID_HANDLE`; un `SrcRect` que se sale de la superficie da
   `STATUS_INVALID_PARAMETER`; un `DstRect` que se sale del target da
   `STATUS_INVALID_PARAMETER`.
5. El **camino legacy**: un `D3DKMTPresent` sin `hSource` da
   `STATUS_SUCCESS`, el contador de presents legacy sube en uno y el de
   superficies **no**.
6. Los **stubs**: `D3DKMTInvalidateActiveVidPn` da `STATUS_SUCCESS` **y** el
   miniport ve un commit nuevo del VidPn (el contador de commits sube);
   `D3DKMTPollDisplayChildren` da `STATUS_SUCCESS`; `D3DKMTFlipOverlay` y
   `D3DKMTGetPresentHistory` dan `STATUS_NOT_SUPPORTED`.

### 10.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Criterio de aceptacion escrito antes de la primera linea de codigo.
2. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6`.
3. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest`.
4. El SDK tiene `DXGKARG_PRESENT_SURFACE` y `DXGKDDI_PRESENTSURFACE` en
   `sdk/include/ddk/d3dkmddi.h`, el campo `DxgkDdiPresentSurface` en
   `DRIVER_INITIALIZATION_DATA` y en `KMDDOD_INITIALIZATION_DATA`
   (`sdk/include/ddk/dispmprt.h`), y `sdk/lib/drivers/rddm/displib/Dxgk.c` lo
   mapea.
5. El kernel entrega la superficie al miniport con un modelo de buffers: el
   modulo nuevo `drivers/wddm/dxgkrnl/dxgpresent.c` tiene `DxgIntPresentSurface()`,
   que pasa el puntero de la superficie y su geometria **sin copiar los
   pixeles**.
6. Los cuatro stubs (`InvalidateActiveVidPn`, `PollDisplayChildren`,
   `FlipOverlay`, `GetPresentHistory`) **no son** no-ops: los dos primeros estan
   implementados de verdad y los dos ultimos contestan `STATUS_NOT_SUPPORTED`
   con el motivo documentado en `docs/nt6/MATRIZ-SOPORTE.md`.
7. El miniport `wddm_dod` implementa `DxgkDdiPresentSurface` y anota la
   superficie, la geometria y los rectangulos que recibe, que salen por sus
   datos privados.
8. La suite propia `DxgkrnlPresentSurface` da **0 fallos**, y **falla si el
   DDI no se invoca** (el contador de superficies tiene que subir).
9. La suite esta registrada en `CMakeLists.txt`, en `testlist.c` y en
   `boot/bootdata/livecd/nt6regtest.cmd` (CRLF), guardada por `if exist
   "%WINDIR%\system32\drivers\wddm_dod.sys"`.
10. Regresion `0x600`: **88 suites** (87 + la nueva), la nueva con 0 fallos,
    `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
    nuevo). La suite `DxgkrnlVidPn` (la del camino legacy) sigue con **0
    fallos**.
11. Regresion `0x502`: **70 suites**, la suite nueva **no existe** (la build de
    5.2 no tiene ni `dxgkrnl` ni el miniport), **27 fallos**, `missing=[]`,
    `crashed=[]`.
12. Smoke `0x600`: `passed: true` (el escritorio se sigue viendo).
13. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
    documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
    3.4 y las desviaciones nuevas (D51 en adelante) en
    `docs/nt6/MATRIZ-SOPORTE.md`.

### 10.6 Commit

| Hash | Commit |
| --- | --- |
| `0847c863432` | `[NT6] Implementa el path de presentacion display-only de dxgkrnl con modelo de buffers` (E6.10, codigo) |

### 10.7 Verificacion ejecutada

| Comprobacion | Resultado |
| --- | --- |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest-nt6` (0x600) | OK |
| `ninja` + `ninja bootcdregtest` en `/home/demox/build-nt6-regtest` (0x502) | OK |
| El SDK | `grep PresentSurface` en `sdk/include/ddk/d3dkmddi.h` (la estructura y el puntero de funcion), en `sdk/include/ddk/dispmprt.h` (los dos campos) y en `sdk/lib/drivers/rddm/displib/Dxgk.c` (el mapeo) |
| Los stubs | `grep -n "STATUS_PROCEDURE_NOT_FOUND" drivers/wddm/dxgkrnl/wddminterface.c`: los que quedan son el `CloseAdapter` de un handle ajeno (para que la emulacion de `gdi32` tome el relevo) y la macro de los stubs que **no** son de presentacion |
| Regresion 0x600 | **88 suites / 8487 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts** del heap del SCM. La suite nueva `DxgkrnlPresentSurface` da **34 checks / 0 fallos** y `DxgkrnlVidPn` (la del camino legacy) sigue con **27 checks / 0 fallos** (`/tmp/opencode/e6run13/reg.json`). Los 27 fallos son **exactamente** los de la linea base |
| Regresion 0x502 | **70 suites / 7796 checks / 27 fallos**, `finished: true`, `missing=[]`, `crashed=[]`, **0 asserts**, y la suite nueva **no existe** (como exige el criterio) (`/tmp/opencode/e6run502c/reg.json`). Los 27 fallos son los de la linea base |
| Smoke (`tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session`) | **PASS** (`passed: true`, version `6.0`, 109.9 s) (`/tmp/opencode/e6smoke2/smoke.json`) |

### 10.8 Las trampas de esta rebanada

- **La primera corrida dio 29 fallos, no 27.** Los dos de mas eran de
  `DxgkrnlVidPn`, y **no** del codigo nuevo: la estructura de datos privados
  del miniport (`WDDM_DOD_PRIVATE_DATA`) **crecio** con los campos de la
  presentacion por superficies, y la copia que hace el apitest
  `DxgkrnlVidPn` seguia con el layout viejo. Con el layout desajustado, el
  test leia los campos a offsets equivocados (`0xc0000023`). La solucion no
  fue tocar el miniport, sino **actualizar la copia del test** (los campos
  nuevos, al final, en el mismo orden). Regla: cuando el miniport crece sus
  datos privados, **todas** las copias que haya en los tests se actualizan.
- **`DXGKRNL_VIDPN_LOCKSTATE` era un typedef local de `dxgvidpn.c`** que
  duplicaba `DXGKRNL_LOCKSTATE`. Al sacar las funciones de estaticas, el
  modulo nuevo necesitaba el tipo, y copiar el typedef hacia el header
  hubiera creado dos tipos distintos para el mismo lock. Se **elimino** el
  typedef local y se usa el del arbol.
- **`DxgIntVidPnLockRelease()` recibe el lockstate por puntero**: si se
  declara como `DXGKRNL_LOCKSTATE` en vez de `PDXGKRNL_LOCKSTATE`, el
  compilador no se queja (el puntero y la estructura tienen el mismo tamano en
  i386), pero el kernel **escribe un `KIRQL` donde el llamante espera un
  puntero**: un fallo que no sale en el build y sale en la ejecucion.
- **El contexto del miniport no se puede comprobar con el lock tomado**: si
  `Ext->MiniportDeviceContext` es `NULL` y se devuelve despues de tomar el
  lock del adaptador, el adaptador se queda bloqueado. La comprobacion va
  **antes** de tomar el lock.
- **La superficie es memoria del usuario**: el kernel no la escanea y el
  miniport tampoco. Copiarla o leerla en modo kernel seria un fallo
  (D52).
- **`D3DKMTPresent` con `hSource` llega a la emulacion de `gdi32` si no hay
  `dxgkrnl`**: la suite se salta entera (`skip`) cuando el miniport no esta
  cargado, en vez de fallar. Por eso la alta en `nt6regtest.cmd` va guarded
  por `if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`.
- **El `STATUS_NOT_SUPPORTED` de `FlipOverlay` y `GetPresentHistory` no cambia
  lo que ve el usuario**: la emulacion de `gdi32` traduce
  `STATUS_PROCEDURE_NOT_FOUND` a `STATUS_NOT_SUPPORTED`. El apitest
  `D3dkmtContract` sigue verde (D53).
- `boot/bootdata/livecd/nt6regtest.cmd` tiene finales de linea **CRLF**: se
  edita con un script que escriba `\r\n`.
- Nunca stagear `ntoskrnl/io/iomgr/rwverify.c` (fichero debris **sin
  trackear**): stagear ficheros explicitos, nunca `git add -A`.
- Documentacion **sin tildes** ni caracteres exoticos.

## 11. Rebanada E6.11 (R4b): el handover de la superficie de redireccion con el compositor

### 11.1 Por que esta rebanada

La rebanada E6.10 (R4a) dejo el path de presentacion **con modelo de buffers**:
el kernel entrega al miniport la **superficie por referencia** (D52), sin
copiar los pixeles. Pero **nadie escanea esa superficie**: el miniport no puede
(es memoria del usuario) y el kernel no copia. La composicion de los pixeles,
que es lo que haria un DWM, no existe.

Esta es la rebanada **R4b** del plan de graficos
(`docs/nt6/WDDM-ROADMAP.md`): el **handover**, el mecanismo por el que el
compositor de `win32ss/dwm/milcore` **recibe** el frame del path nuevo y
**devuelve** la presentacion (la superficie ya compuesta) al path, que la
entrega al miniport.

El problema de fondo es que **el compositor y el cliente son procesos
distintos**, asi que el frame tiene que pasar de uno a otro, y ReactOS **no
tiene** superficie de redireccion en win32k (D18). El mecanismo tiene que
existir de cero.

### 11.2 Que se implementa

**SDK**

- `sdk/include/reactos/rddm/dxgcompositor.h` (nuevo): el **contrato** del
  handover, en un solo sitio. Lo incluyen **las tres** partes (el kernel, el
  modulo del compositor y la prueba), asi que no hay copias del layout:
  - los dos codigos de IOCTL (`IOCTL_DXGKRNL_COMPOSITOR_REGISTER` y
    `IOCTL_DXGKRNL_COMPOSITOR_UNREGISTER`), escritos con la aritmetica de
    `CTL_CODE` para que el header no dependa del orden de los includes;
  - `DXGKRNL_COMPOSITOR_REGISTRATION`: los **handles** de los dos eventos del
    handover (son `PVOID` y no `HANDLE` porque el header se comparte entre
    user mode y kernel mode);
  - `DXGKRNL_REDIRECTION_HEADER`: el **descriptor** del handover (la cabecera
    de la seccion compartida), con la geometria, los rectangulos de origen y
    de destino, y los dos contadores que el compositor escribe para que el
    cliente sepa que el handover ha ocurrido.

**Kernel** (`drivers/wddm/dxgkrnl/`)

- `dxgcompositor.c` (nuevo): el estado del compositor (los dos eventos y un
  `ERESOURCE` que los serializa), `DxgIntCompositorRegister()` (que
  **referencia** los dos eventos con `ObReferenceObjectByHandle` y **no**
  copia ningun pixel), `DxgIntCompositorUnregister()`,
  `DxgIntCompositorIsRegistered()` y `DxgIntCompositorHandover()`, que es el
  `KeSetEvent` + `KeWaitForSingleObject` (con un timeout de 5 s).
- `dxgkrnl.c`: los dos IOCTL se atienden en `DxgkDispatchDeviceControl()`, y
  `DriverEntry` inicializa el estado del compositor.
- `dxgpresent.c`: `DxgIntPresentSurface()` llama al handover **despues** de
  validar la superficie y **antes** de llamar al miniport, y **solo** si hay
  un compositor registrado. Sin compositor, el path es **exactamente** el de
  E6.10.

**El compositor** (`win32ss/dwm/milcore/core/compositor/`, nuevo)

- `dwmcompositor.c`: `MilCoreCompositor_Start()` crea la **seccion
  compartida** con nombre, la mapea, crea los dos eventos del handover, se
  registra en el kernel con el IOCTL y levanta su hilo;
  `MilCoreCompositor_Stop()` se da de baja en el kernel y suelta todo. El
  hilo **escanea** la superficie (lee el descriptor, valida el magico, el
  tamano, la geometria y los rectangulos) y **compone**: copia el rectangulo
  de origen al de destino **dentro de la misma seccion** (D57) y avisa con el
  evento de "frame compuesto".
- Es un modulo en **C**, para que la prueba lo pueda enlazar sin el resto del
  motor de milcore (que necesita `d3dx9_36`), y `milcore.spec` exporta
  `MilCoreCompositor_Start` y `MilCoreCompositor_Stop`.

**La prueba**

- `modules/rostests/apitests/dxgkrnl/DxgkrnlCompositor.c` (nuevo): la suite
  `DxgkrnlCompositor`.

### 11.3 La semantica y sus desviaciones

El camino, de punta a punta:

```
cliente: compone los pixeles en la seccion compartida, escribe el descriptor
        -> D3DKMTPresent(hSource = la allocation sobre la seccion)
kernel:  valida la superficie y los rectangulos (path de R4a)
        -> KeSetEvent(HayFrame)         (el handover)
        -> KeWaitForSingleObject(Compuesto, 5 s)
compositor: despierta, escanea la seccion, compone (copia el rectangulo de
        origen al de destino), KeSetEvent(Compuesto) desde user mode
kernel:  sigue con el path de R4a: entrega la superficie (ya compuesta) al
        miniport por referencia
```

**No hay ni una copia de los pixeles en el kernel**: la superficie que el
miniport recibe es la misma que el compositor compuso, porque los dos ven las
mismas paginas de la seccion compartida. El miniport sigue sin tocar la
superficie (D52).

**D54: el compositor se registra en el kernel con un IOCTL propio** de
`dxgkrnl`, no con una API de D3DKMT. Motivo: el registro es del
**compositor**, no de un device de cliente, y en Windows el compositor se
registra en el kernel por un camino que no es `D3DKMT*`. El IOCTL lleva los
**handles de los dos eventos**, que el kernel referencia (no copia ni los
pixeles ni el descriptor). El registro va por el device `\\.\DxgKrnl`, que es
el mismo que usa el resto del path de presentacion.

**D55: el descriptor del handover lo escribe el cliente**, no el kernel.
Motivo: el kernel conoce los rectangulos, pero no puede escribirlos en la
seccion compartida sin mapearla, y el `MmMapViewOfSection` de ReactOS solo
mapea en el contexto de un proceso, no en el del kernel. El cliente los
conoce porque son los que ha pedido, y escribe en la seccion con su propia
vista, sin residinguir nada en modo kernel.

**D56: D18 queda cerrada a medias**: el **handover** existe y esta verificado
(el compositor recibe el frame del path nuevo, compone y devuelve la
presentacion, y el miniport recibe la superficie ya compuesta), pero **el
escritorio sigue sin dibujarse por `dxgkrnl`**: GDI escribe directo al
framebuffer del driver de display y **win32k no tiene superficie de
redireccion**, asi que no hay todavia quien llene la seccion compartida con el
escritorio. Lo que falta es la redireccion de win32k (una rebanada posterior),
no el mecanismo de handover.

**D57: el compositor compone en el sitio**: el rectangulo de origen se copia
al rectangulo de destino **dentro de la misma seccion compartida** (con
`memmove`, porque pueden solaparse). No hay un frame de salida aparte,
porque el path de R4a entrega al miniport la superficie que el cliente
presento (por referencia, D52), y esa superficie tiene que ser la que queda
compuesta.

**D58: el descriptor y los pixeles no comparten bytes**. El descriptor (la
cabecera de la seccion) sigue en el offset 0, pero los pixeles empiezan en
`DXGKRNL_REDIRECTION_PIXEL_OFFSET` (256), asi que la seccion compartida es:

```
offset 0                                el descriptor (68 bytes)
offset DXGKRNL_REDIRECTION_PIXEL_OFFSET  los pixeles (Width * Height * BytesPerPixel)
```

El motivo es que la composicion es **en el sitio** (D57): con el descriptor en
el offset 0, un rectangulo de destino que empieza en (0,0) **pisa el
descriptor** con los pixeles. El bucle de copia relee los rectangulos del
descriptor en cada iteracion, asi que desde la segunda fila copiaba con los
rectangulos de un descriptor corrupto (la copia se iba a una direccion de
memoria cualquiera y el hilo del compositor se caia con un
`STATUS_ACCESS_VIOLATION`). Ademas, los dos contadores que el compositor
escribe al final (`ComposedSequence` y `ComposedCount`) caian **dentro** del
rectangulo de destino, asi que los pixeles compuestos no eran el patron que
la prueba pedia. Con el offset, el descriptor y los pixeles son zonas
disjuntas y la composicion no lo puede tocar. Como segunda barrera, el
compositor **lee el descriptor una vez**, a locales, antes del bucle de copia:
asi, aunque un descriptor corrupto llegara a la seccion, los rectangulos del
bucle serian los de la copia local y no los que la copia acaba de escribir.

El miniport sigue recibiendo la superficie **por referencia** (D52): lo que
recibe es la direccion de los pixeles (`pSystemMem` del cliente), y su
geometria y su pitch no cambian.

### 11.4 La prueba

La suite `DxgkrnlCompositor`
(`modules/rostests/apitests/dxgkrnl/DxgkrnlCompositor.c`) comprueba el
handover **de punta a punta**, y lo hace con **dos procesos**, porque el
compositor y el cliente lo son:

1. El **cliente** (el proceso de la prueba) crea los dos eventos de
   sincronizacion ("listo" y "para"), **lanza el compositor como proceso
   hijo** (el mismo ejecutable, con un marcador en la linea de ordenes) y
   espera a que el hijo registre el compositor en el kernel.
2. El **compositor** (el proceso hijo) abre los eventos por su nombre, arranca
   (`MilCoreCompositor_Start()`) y avisa de que esta listo. El compositor
   crea la **seccion compartida** con nombre.
3. El cliente **abre la seccion por su cuenta** (la vista del cliente) y la
   mapea: las dos vistas son las mismas paginas.
4. El cliente crea la **allocation** de `dxgkrnl` **sobre esa vista**
   (`D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP` con `pSystemMem` apuntando a
   los **pixeles**, que estan en `DXGKRNL_REDIRECTION_PIXEL_OFFSET`, no al
   descriptor), toma la propiedad de la fuente 0 y **presenta** con los
   rectangulos explicitos ((10,20)-(110,120) -> (0,0)-(100,100)).
5. Lo que se comprueba:
   - el **miniport recibio la presentacion**: el contador de superficies subio
     en uno, la superficie que recibio es la del cliente (la misma direccion)
     y los rectangulos son los que se pidieron (esto es lo que **falla si el
     DDI no se invoca**);
   - el **compositor compuso**: el `ComposedSequence` de la cabecera es el de
     este frame, el `ComposedCount` subio, y el **patron** del rectangulo de
     origen esta ahora en el rectangulo de destino (y **no** fuera de el);
   - el camino **sin** compositor sigue siendo el de E6.10: se para el
     compositor, se vuelve a presentar y el miniport recibe la superficie
     **sin** esperar a nadie.
6. El **fallo que tiene que detectar**: sin el handover, el patron no llega al
   rectangulo de destino (el compositor no compuso) y los contadores de la
   cabecera se quedan a cero.

### 11.5 Criterios de aceptacion

Se escribieron antes del cambio, en `/home/demox/orch/ESTADO-e6.md`.

1. Criterio de aceptacion escrito antes de la primera linea de codigo.
2. Build `0x600` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6`.
3. Build `0x502` limpio: `ninja` y `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest`.
4. El SDK tiene la cabecera compartida `sdk/include/reactos/rddm/dxgcompositor.h`
   con los dos codigos de IOCTL, `DXGKRNL_COMPOSITOR_REGISTRATION` y
   `DXGKRNL_REDIRECTION_HEADER`, y la incluyen **las tres** partes (el kernel,
   el modulo del compositor y la prueba) para que no haya copias del layout.
5. Kernel: `drivers/wddm/dxgkrnl/dxgcompositor.c` (nuevo) tiene
   `DxgIntCompositorRegister()` (que referencia los dos eventos con
   `ObReferenceObjectByHandle` y **no** copia ningun pixel),
   `DxgIntCompositorUnregister()` y `DxgIntCompositorHandover()`, que es la
   llamada al `KeSetEvent` + `KeWaitForSingleObject`. Los dos IOCTLs se
   atienden en `DxgkDispatchDeviceControl()` de `dxgkrnl.c`.
6. El path de presentacion (`DxgIntPresentSurface()`, en `dxgpresent.c`)
   llama al handover **despues** de validar la superficie y **antes** de
   llamar al miniport, y **solo** si hay un compositor registrado. Sin
   compositor, el path es **exactamente** el de E6.10 (mismo codigo, mismos
   errores, mismos contadores).
7. El compositor esta en `win32ss/dwm/milcore/core/compositor/` (nuevo): crea
   la seccion compartida con nombre, la mapea, crea los dos eventos, se
   registra en el kernel con el IOCTL, levanta su hilo, y en el hilo
   **escanea** la seccion y **compone** (copia el rectangulo de origen al de
   destino).
8. Suite propia `DxgkrnlCompositor` (apitest) con **0 fallos**, que ademas
   **falla si el handover no ocurre**.
9. La suite esta registrada en `CMakeLists.txt`, en `testlist.c` y en
   `boot/bootdata/livecd/nt6regtest.cmd` (CRLF), guardada por `if exist
   "%WINDIR%\system32\drivers\wddm_dod.sys"`.
10. Regresion `0x600`: **89 suites** (88 + la nueva), la nueva con 0 fallos,
    `missing=[]`, `crashed=[]` y **27 fallos** (los de la linea base, ninguno
    nuevo). Las suites `DxgkrnlPresentSurface` y `DxgkrnlVidPn` siguen con
    **0 fallos**.
11. Regresion `0x502`: **70 suites**, la suite nueva **no existe** (la build
    de 5.2 no tiene ni `dxgkrnl` ni el miniport), **27 fallos**, `missing=[]`,
    `crashed=[]`.
12. Smoke `0x600`: `passed: true` (el escritorio se sigue viendo).
13. Commits separados: el de codigo con `[NT6] <resumen en espanol>` y el de
    documentacion en otro commit, con los hashes en `HANDOFF-AI.md` seccion
    3.4 y las desviaciones nuevas (D54 en adelante) en
    `docs/nt6/MATRIZ-SOPORTE.md`.

### 11.6 Commit

| Hash | Commit |
| --- | --- |
| `d82eb00f103` | `[NT6] Implementa la integracion del compositor de Milcore con el path de presentacion de dxgkrnl` (E6.11, codigo) |
| `3e0202c3fb4` | `[NT6] Separa el descriptor del handover de los pixeles de la superficie de redireccion` (E6.11, arreglo del layout de la seccion compartida, D58) |

### 11.7 Verificacion ejecutada

| Comprobacion | Comando | Resultado |
| --- | --- | --- |
| Build 0x600 | `ninja -C /home/demox/build-nt6-regtest-nt6` y `... bootcdregtest` | OK, sin errores |
| Build 0x502 | `ninja -C /home/demox/build-nt6-regtest` y `... bootcdregtest` | OK, sin errores |
| Regresion 0x600 | `tools/nt6/regtest.py --two-stages --kdb-stack` (`/tmp/opencode/e611fix3/reg.json`) | **89 suites**, 8512 checks, **27 fallos**, `missing=[]`, `crashed=[]`, sin "Unhandled exception"; `DxgkrnlCompositor` **25 checks / 0 fallos** |
| Regresion 0x502 | `tools/nt6/regtest.py --two-stages --kdb-stack` (`/tmp/opencode/e611fix502/reg.json`) | **70 suites**, 7796 checks, **27 fallos**, `missing=[]`, `crashed=[]`; la suite nueva **no existe** (la build de 5.2 no tiene ni `dxgkrnl` ni el miniport) |
| Smoke 0x600 | `tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session` (`/tmp/opencode/e611smoke/smoke.json`) | **PASS** (`passed: true`, 107.0 s, version 6.0) |

Las otras siete suites de `dxgkrnl` siguen con 0 fallos: `DxgKrnlHandshake`
(19), `DxgkrnlAlloc` (17), `DxgkrnlPresentSurface` (34), `DxgkrnlSched` (33),
`DxgkrnlSync` (19), `DxgkrnlVidPn` (27) y `StartDxgKrnl` (5).

La traza del handover en el log de serie de la corrida de 0x600
(`/tmp/opencode/e611fix3/work/serial.log`):

```
(drivers/wddm/dxgkrnl/dxgkrnl.c:200) DxgKrnl: IOCTL del compositor 0x230044
(drivers/wddm/dxgkrnl/dxgcompositor.c:143) DxgKrnl: compositor registrado (listo B408FD70, compuesto B40A6CE0)
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:669) WddmDod: DxgkDdiPresentSurface surface=00B80100 source=0
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:715) WddmDod: superficie 2: 640x480, pitch 2560, origen (10,20)-(110,120)
compositor: copiando 100x100 desde (10,20) a (0,0) de la vista 00B80100
DxgkrnlCompositor: 25 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

La vista `00B80100` es la del cliente mas `DXGKRNL_REDIRECTION_PIXEL_OFFSET`
(256): el compositor compone en los pixeles, no en el descriptor.

### 11.8 Las trampas de esta rebanada

- **El descriptor del handover y los pixeles no pueden compartir bytes**
  (D58). Con el descriptor en el offset 0 de la seccion compartida, el
  rectangulo de destino de la prueba ((0,0)-(100,100)) **empezaba en el
  principio de la superficie**, asi que la primera fila de la copia **piso
  el descriptor**. El bucle de copia relee `Header->SourceRect` y
  `Header->TargetRect` en cada iteracion, de modo que desde la segunda fila
  ya copiaba con los rectangulos de un descriptor corrupto: el `memmove` iba a
  una direccion de memoria cualquiera y el **hilo del compositor se caia con
  un `STATUS_ACCESS_VIOLATION`** (fallo en `ntdll.dll`, en la copia). Dos
  sintomas mas, del mismo origen: los contadores `ComposedSequence` y
  `ComposedCount` (offsets 60 y 64 del descriptor) caian **dentro** del
  rectangulo de destino, asi que los pixeles compuestos no eran el patron; y
  las dos comprobaciones de los contadores **pasaban en falso**, porque los
  bytes del patron (`0x11223344`) hacen que `Sequence` y `ComposedSequence`
  sean iguales y que `ComposedCount` sea "al menos 1". La regla: **el
  descriptor y los pixeles son zonas disjuntas de la seccion**, y el
  compositor **lee el descriptor una vez**, a locales, antes del bucle.
- **El payload de un IOCTL `METHOD_BUFFERED` esta en
  `Irp->AssociatedIrp.SystemBuffer`, no en `Irp->UserBuffer`.** Para
  `METHOD_BUFFERED`, el I/O manager copia el buffer de entrada en un buffer
  del sistema y **pone en `UserBuffer` el buffer de salida del llamante**
  (`ntoskrnl/io/iomgr/irp.c:987`). Como el registro del compositor no tiene
  buffer de salida, `UserBuffer` es `NULL` y el driver se rechazaba **a si
  mismo** el registro con `STATUS_BUFFER_TOO_SMALL` (el error 122 que veia el
  compositor). La regla: en un IOCTL `METHOD_BUFFERED` se lee y se escribe
  `AssociatedIrp.SystemBuffer`, y el tamano del payload es
  `Parameters.DeviceIoControl.InputBufferLength`.
- **Los argumentos de la linea de ordenes no estan terminados en cero.** Un
  puntero al principio de un argumento de la linea de ordenes de Windows
  apunta al **resto** de la linea, porque los argumentos van separados por
  espacios y no hay ningun terminador: el compositor recibia como nombre de
  evento `"DxgKrnlCompositorReady DxgKrnlCompositorStop
  DxgKrnlCompositorSurface"` y no encontraba ningun evento con ese nombre. El
  arreglo es **copiar** el argumento a un buffer terminado en cero.
- **`CreateProcessW` con la linea de ordenes como `lpApplicationName` no
  funciona**: `lpApplicationName` es el **nombre del ejecutable**, no la linea
  de ordenes. Con la linea de ordenes en `lpApplicationName` la llamada
  falla y el compositor no arranca nunca.
- **El proceso hijo no puede imprimir el resumen del marco de pruebas**: el
  marco de pruebas (`sdk/include/wine/test.h`) imprime una linea de resumen
  por cada ejecucion, y el arnes la lee para contar la suite. El proceso del
  compositor termina con `ExitProcess(0)` **antes** de que el marco imprima
  nada, para que la unica linea de resumen sea la del cliente.
- **Los eventos de user mode tienen el cuerpo de un `KEVENT`**
  (`ntoskrnl/ex/event.c`), asi que `ObReferenceObjectByHandle` devuelve
  justo lo que quieren `KeSetEvent` y `KeWaitForSingleObject`. Es lo que
  hace posible el handover entre dos procesos.
- **El device `\\.\DxgKrnl` se abre desde user mode**: el driver lo crea con
  `IoCreateDevice(..., FILE_DEVICE_VIDEO, FILE_DEVICE_SECURE_OPEN, ...)` y
  sin descriptor de seguridad, asi que el I/O manager le pone el descriptor
  por defecto (`SePublicDefaultUnrestrictedDacl` con los administradores en
  RWX, `ntoskrnl/io/iomgr/device.c:829`). El usuario del LiveCD es
  administrador.
- **El `ERESOURCE` del compositor no se puede tomar en el handover si el
  waiting puede tomar tambien el lock del adaptador**: el handover espera
  (`KeWaitForSingleObject`) **con el recurso del compositor tomado**, y el
  hilo del compositor **no** necesita ese lock (solo toca su seccion), asi
  que no hay interbloqueo.
- `boot/bootdata/livecd/nt6regtest.cmd` tiene finales de linea **CRLF**: se
  edita con un script que escriba `\r\n`.
- Nunca stagear `ntoskrnl/io/iomgr/rwverify.c` (fichero debris **sin
  trackear**): stagear ficheros explicitos, nunca `git add -A`.
- Documentacion **sin tildes** ni caracteres exoticos.

## 12. Rebanada E6.12 (R5): el ownership exclusivo real y el handover de la pantalla

### 12.1 Por que esta rebanada

Las rebanadas E6.10 (R4a) y E6.11 (R4b) dejaron el path de presentacion
display-only con handover: el miniport recibe la superficie ya compuesta. Lo
que **no** existia era el **ownership exclusivo de verdad**, que es la
rebanada **R5** del plan de graficos (`docs/nt6/WDDM-ROADMAP.md`).

El estado antes de esta rebanada, medido en el arbol:

- `NtGdiDdDDICheckExclusiveOwnership` (el syscall de win32k que responde a
  `D3DKMTCheckExclusiveOwnership`) **devolvia `FALSE` fijo**, con el
  comentario *"We don't support DWM at this time"*: la pregunta *"tengo yo la
  propiedad exclusiva de alguna fuente?"* no se podia responder porque nadie
  la respondia.
- El camino **emulado** de user mode (`D3DKMTEmuSetVidPnSourceOwner`) contestaba
  `STATUS_NOT_SUPPORTED` al **tomar** la propiedad (solo se podia soltar).
- El camino **real** de `dxgkrnl` (`DxgIntVidPnSetSourceOwner`) ya tomaba la
  propiedad en exclusiva y rechazaba con `STATUS_ACCESS_DENIED` si la fuente
  era de otro proceso, pero **no habia ningun camino** para que el compositor
  (el DWM, **otro proceso**) cediera la pantalla: sin el, el handover
  pantalla <-> DWM es imposible.

La razon de fondo es la misma que en R4b: el compositor y el cliente son
**procesos distintos** y el kernel es el unico que puede hablar con los dos.

### 12.2 Que se implementa

**SDK**

- `sdk/include/reactos/rddm/rxgkinterface.h`: el callback nuevo del provider,
  `RxgkIntPfnCheckExclusiveOwnership` (con su tipo
  `DXGADAPTER_CHECKEXCLUSIVEOWNERSHIP`), va **al final** de la tabla
  `REACTOS_WIN32K_DXGKRNL_INTERFACE`: anadir un miembro al final no cambia el
  sitio de los que ya estaban, asi que las dos partes siguen hablando el
  mismo idioma. Es el **primer callback que no recibe una peticion**: la
  pregunta es sobre el **proceso que llama**, no sobre un adaptador.
- `sdk/include/reactos/rddm/dxgcompositor.h`: el registro del compositor
  (`DXGKRNL_COMPOSITOR_REGISTRATION`) crece con los dos eventos de la pantalla
  (`ScreenLostEvent` y `ScreenGainedEvent`) y la cabecera de la redireccion
  (`DXGKRNL_REDIRECTION_HEADER`) crece con los dos contadores
  (`ScreenLostCount` y `ScreenGainedCount`). El `Size` del registro es la
  version del contrato: el kernel rechaza un registro cuyo tamano no conoce
  (`C_ASSERT(sizeof(DXGKRNL_COMPOSITOR_REGISTRATION) == 20)`).

**Kernel** (`drivers/wddm/dxgkrnl/`)

- `dxgcompositor.c`: el estado del compositor gana los dos eventos de la
  pantalla y **el pid del compositor**, que el kernel sabe por el proceso del
  IOCTL de registro. Cuatro funciones nuevas:
  `DxgIntCompositorGetProcessId()`, `DxgIntCompositorIsOwner()` (ese proceso
  es el compositor, o sea el dueno de la pantalla del escritorio),
  `DxgIntCompositorNotifyScreenLost()` y `DxgIntCompositorNotifyScreenGained()`
  (los avisos, con `KeSetEvent(..., IO_NO_INCREMENT, FALSE)`).
- `dxgvidpn.c`: `DxgIntVidPnSetSourceOwner()` hace el **handover**: si la
  fuente la tiene **en exclusiva el compositor**, se la cede al cliente (y le
  avisa de que ha perdido la pantalla); si la tiene **otro proceso**, sigue
  rejecting con `STATUS_ACCESS_DENIED` (el sentido de "exclusiva" no cambia).
  Al **soltar** la propiedad, la fuente **vuelve al compositor**, que es su
  dueno (y le avisa de que la ha recuperado).
- `wddminterface.c`: `DxgIntCheckExclusiveOwnership()` recorre los
  adaptadores y responde `TRUE` si alguna fuente **en exclusiva** pertenece
  al proceso que llama.

**win32k** (`win32ss/gdi/ntgdi/d3dkmt.c`)

- `NtGdiDdDDICheckExclusiveOwnership` consulta al provider (ya no `FALSE`
  fijo); sin provider contesta `FALSE`.

**gdi32 (user mode)** (`win32ss/gdi/gdi32_vista/d3dkmt.c`)

- `D3DKMTEmuSetVidPnSourceOwner` **puede tomar** la propiedad (ya no
  `STATUS_NOT_SUPPORTED`): el adaptador emulado no tiene un VidPn que
  commitear, pero tampoco tiene nada que se lo impida.

**El compositor** (`win32ss/dwm/milcore/core/compositor/dwmcompositor.c`)

- Crea los dos eventos nuevos (**de reinicio manual**, para que dos avisos
  seguidos no se pierdan), los da en el registro, los espera en su hilo (que
  ahora espera **cuatro** handles) y publica los dos contadores en la cabecera
  de la redireccion, que es la unica forma que el cliente tiene de saber que
  el handover ha pasado (el compositor es otro proceso).

**La prueba**

- `modules/rostests/apitests/dxgkrnl/DxgkrnlOwnership.c` (nuevo): la suite
  `DxgkrnlOwnership`.

### 12.3 La semantica y sus desviaciones

El camino, de punta a punta:

```
cliente: D3DKMTSetVidPnSourceOwner(EXCLUSIVE, fuente 0)
kernel:  la fuente no tiene dueno -> el cliente es el dueno, commit y present
cliente: D3DKMTSetVidPnSourceOwner(0 fuentes)   (suelta)
kernel:  la fuente vuelve al compositor (su dueno) -> KeSetEvent(ScreenGained)
compositor: cuenta el cambio (ScreenGainedCount) en la cabecera compartida
cliente: D3DKMTSetVidPnSourceOwner(EXCLUSIVE, fuente 0)   (vuelve a tomar)
kernel:  la fuente la tiene el compositor -> se la cede -> KeSetEvent(ScreenLost)
compositor: cuenta el cambio (ScreenLostCount) en la cabecera compartida
cliente: D3DKMTPresent(...)  (el cliente sobrevive al cambio de ownership)
```

**D59: el handover del ownership lo media el kernel.** El compositor no cede
la propiedad: no hay un camino de user mode para que lo haga sin bloquearse
(el compositor esta esperando frames, no dueno). El kernel transfiere la
propiedad y le avisa al compositor con un evento. El motivo: el compositor es
**otro proceso** y el kernel es el unico que puede hablar con los dos.

**D60: la notificacion de la pantalla perdida/recuperada es informativa.** El
compositor **sigue componiendo** los frames del cliente, porque en este arbol
el compositor es quien compone la superficie de redireccion (D57). En Windows
la exclusividad aparta al DWM del frame, pero aqui no hay todavia el desktop
que componer (D56).

**D61: `NtGdiDdDDICheckExclusiveOwnership` no tiene parametros**, asi que el
callback nuevo del provider es el primero que no recibe una peticion: el
provider responde por el **proceso entero** (`TRUE` si tiene alguna fuente en
exclusiva). La consecuencia es que la comprobacion es **del proceso que
llama**, no "entre procesos".

**D62: el camino emulado de user mode puede tomar la propiedad.** Ya no
contesta `STATUS_NOT_SUPPORTED`: el adaptador emulado no tiene un VidPn que
commitear, pero tampoco tiene nada que se lo impida (ni una fuente que otro
proceso pueda tener en exclusiva). La propiedad emulada **no se recuerda**:
no hay estado que guardar.

**D63: la comprobacion entre procesos sigue sin implementarse.** La API de
Windows `D3DKMTCheckVidPnExclusiveOwnership` necesita el **adaptador** y el
**source**, y no hay syscall con parametros para ella en este arbol
(`D3DKMTCheckVidPnExclusiveOwnership` se responde en user mode y devuelve
`STATUS_NOT_SUPPORTED`); anadir un syscall tocaria la tabla de syscalls de
win32k (la de Wine). Lo que si se puede consultar es si el **proceso que
llama** tiene la propiedad exclusiva, y eso lo dice el kernel
(`D3DKMTCheckExclusiveOwnership`). Se documenta, no se finge.

**El miniport no participa en el ownership.** El `DxgkDdiSetVidPnSourceOwner`
no lo implementa el miniport display-only, y `WDDM_DOD_PRIVATE_DATA`'s
`SourceOwnerCount` es solo el numero de fuentes commiteadas: el kernel es el
que sabe quien tiene cada fuente, y no hay informacion entre procesos desde
el miniport.

### 12.4 La prueba

La suite `DxgkrnlOwnership`
(`modules/rostests/apitests/dxgkrnl/DxgkrnlOwnership.c`) comprueba el
ownership y el handover **de punta a punta**, y lo hace con **dos procesos**,
porque el compositor y el cliente lo son (el patron de E6.11):

1. El **cliente** (el proceso de la prueba) crea los dos eventos de
   sincronizacion ("listo" y "para"), **lanza el compositor como proceso
   hijo** (el mismo ejecutable, con un marcador en la linea de ordenes) y
   espera a que el hijo registre el compositor en el kernel.
2. El **compositor** (el proceso hijo) abre los eventos por su nombre, arranca
   (`MilCoreCompositor_Start()`) y avisa de que esta listo. El compositor
   crea la **seccion compartida** con nombre.
3. El cliente **abre la seccion por su cuenta** (la vista del cliente) y la
   mapea: las dos vistas son las mismas paginas.
4. El cliente abre el adaptador, crea el device, y entonces:

   | # | Paso | Lo que tiene que pasar |
   | --- | --- | --- |
   | 1 | `D3DKMTCheckExclusiveOwnership()` | `FALSE`: nadie tiene la propiedad |
   | 2 | `D3DKMTSetVidPnSourceOwner(EXCLUSIVE, 0)` | `STATUS_SUCCESS` y el check pasa a `TRUE` |
   | 3 | `D3DKMTSetVidPnSourceOwner(0 fuentes)` | `STATUS_SUCCESS`, el check pasa a `FALSE` y el `ScreenGainedCount` del compositor **sube** (la pantalla vuelve al compositor) |
   | 4 | `D3DKMTSetVidPnSourceOwner(EXCLUSIVE, 0)` | `STATUS_SUCCESS`, el check pasa a `TRUE` y el `ScreenLostCount` **sube** (el handover desde el compositor) |
   | 5 | `D3DKMTPresent(...)` | el cliente **sobrevive** al cambio de ownership: el miniport recibe la superficie y el compositor compone el frame |

5. Lo que se comprueba ademas:
   - el **miniport recibio la presentacion** (el contador de superficies subio
     en uno);
   - el **compositor compuso** el frame (el `ComposedSequence` es el de este
     frame y el **patron** del rectangulo de origen esta en el de destino);
   - los **dos contadores del handover** siguen vivos: el cliente escribe el
     descriptor **sin vaciar la cabecera entera** (los contadores viven ahi),
     asi que el vacio del descriptor no los toca.
6. El **fallo que tiene que detectar**: sin el handover, los contadores del
   compositor no suben y el check no cambia de verdad; sin la propiedad real,
   el check se queda en `FALSE` con la fuente tomada.

### 12.5 Criterios de aceptacion

1. Criterio de aceptacion **escrito antes** de la primera linea de codigo (en
   `/home/demox/orch/ESTADO-e6.md` y `/home/demox/orch/SIGUIENTE-e6.md`).
2. **Build 0x600 limpio** (`ninja` y `ninja bootcdregtest`).
3. **Build 0x502 limpio** (`ninja` y `ninja bootcdregtest`).
4. **SDK**: el tipo y el miembro del callback nuevo del provider, y el
   registro del compositor con los dos eventos de la pantalla y la cabecera de
   la redireccion con los dos contadores. Las tres partes (kernel, compositor
   y prueba) siguen incluyendo **el mismo** header.
5. **Kernel**: `DxgIntCheckExclusiveOwnership()`, el handover en
   `DxgIntVidPnSetSourceOwner()`, el pid del compositor y los dos avisos en
   `dxgcompositor.c`, y el callback nuevo en la tabla de la interfaz.
6. **win32k**: `NtGdiDdDDICheckExclusiveOwnership` consulta al provider; sin
   provider contesta `FALSE`.
7. **gdi32**: `D3DKMTEmuSetVidPnSourceOwner` puede tomar la propiedad.
8. **El compositor**: crea los dos eventos, los da en el registro, los espera
   en su hilo y publica los dos contadores.
9. **Suite propia `DxgkrnlOwnership`** con **0 fallos**, con los cinco pasos
   de la tabla de arriba.
10. **Registro de la suite** en `CMakeLists.txt`, en `testlist.c` y en
    `boot/bootdata/livecd/nt6regtest.cmd` (**CRLF**), guardada por `if exist
    "%WINDIR%\system32\drivers\wddm_dod.sys"`.
11. **Regresion 0x600**: **90 suites**, la nueva con 0 fallos, `missing=[]`,
    `crashed=[]` y **27 fallos** (los de la linea base, ninguno nuevo).
    `DxgkrnlCompositor`, `DxgkrnlPresentSurface` y `DxgkrnlVidPn` siguen con
    **0 fallos**.
12. **Regresion 0x502**: **70 suites**, la suite nueva **no existe** (la build
    de 5.2 no tiene ni `dxgkrnl` ni el miniport), **27 fallos**,
    `missing=[]`, `crashed=[]`.
13. **Smoke 0x600**: `passed: true`.
14. **Commits separados**: codigo con `[NT6] <resumen en espanol>` y
    documentacion en otro commit, con los hashes en
    `docs/nt6/HANDOFF-AI.md` seccion 3.4 y las desviaciones nuevas (D59 a
    D63) en `docs/nt6/MATRIZ-SOPORTE.md`.

### 12.6 Commit

- Codigo: `f08277b8d77` `[NT6] Implementa el ownership exclusivo real de dxgkrnl y el handover de la pantalla`.
- Documentacion: `[NT6] Documenta la rebanada del ownership exclusivo real de dxgkrnl`
  (hash en `docs/nt6/HANDOFF-AI.md` seccion 3.4).

### 12.7 Verificacion ejecutada

| Que | Como | Resultado |
| --- | --- | --- |
| Build 0x600 | `ninja` en `/home/demox/build-nt6-regtest-nt6` | **limpio** (13250 objetivos, sin errores) |
| ISO 0x600 | `ninja bootcdregtest` | `bootcdregtest.iso` generado (sha256 `6c21ac2bc4c8388390be3308f035d9aa69406b7315c398763532039cf3e646de`) |
| Build 0x502 | `ninja` en `/home/demox/build-nt6-regtest` | **limpio** (la suite nueva no se compila: el directorio `dxgkrnl` de los apitests es solo de la linea `0x600+`) |
| ISO 0x502 | `ninja bootcdregtest` | `bootcdregtest.iso` generado |
| Smoke 0x600 | `python3 tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session --timeout 300 --json-out /tmp/opencode/e612smoke/smoke.json` | **PASS** (`passed: true`, version `6.0`, 105.9 s, `failures: []`) |
| Regresion 0x600 | `python3 tools/nt6/regtest.py --iso .../bootcdregtest.iso --two-stages --timeout 1200 --suite-timeout 240 --kdb-stack --json /tmp/opencode/e612reg600b/reg.json` | **90 suites**, 8539 checks, **27 fallos**, `missing: []`, `crashed: []` (los mismos 9 suites y 27 fallos que la linea base: `DefaultActCtx` 1, `FindActCtxSectionStringW` 10, `JapaneseCalendar` 1, `MultiByteToWideChar` 1, `SaferIdentifyLevel` 1, `ServiceNetwork` 1, `SystemFirmware` 10, `TunnelCache` 1, `eventlog_supp` 1) |
| La suite nueva | el JSON de la regresion 0x600 | `DxgkrnlOwnership`: **27 checks, 0 fallos** |
| Las suites de graficos | el JSON de la regresion 0x600 | `DxgkrnlAlloc` 17/0, `DxgkrnlCompositor` 25/0, `DxgkrnlPresentSurface` 34/0, `DxgkrnlSched` 33/0, `DxgkrnlSync` 19/0, `DxgkrnlVidPn` 27/0 |
| El contrato de `gdi32` | el JSON de la regresion 0x600 | `D3dkmtContract`: **28 checks, 0 fallos** (antes fallaba con el `STATUS_NOT_SUPPORTED` de D62) |
| Regresion 0x502 | `python3 tools/nt6/regtest.py --iso .../bootcdregtest.iso --two-stages --timeout 1200 --suite-timeout 240 --kdb-stack --json /tmp/opencode/e612reg502/reg.json` | **70 suites**, 7796 checks, **27 fallos**, `missing: []`, `crashed: []` |

### 12.8 Las trampas de esta rebanada

- **El syscall ya existia**: `SVC_(GdiDdDDICheckExclusiveOwnership, 0)` esta
  en `win32ss/w32ksvc32.h:698`, asi que el camino de user mode ya era
  alcanzable (`gdi32.spec:616` reenvia `D3DKMTCheckExclusiveOwnership()` al
  syscall). Lo que faltaba era el **provider** que respondiera.
- **El contrato de `gdi32` hay que actualizarlo con el cambio de
  comportamiento**: la suite `D3dkmtContract` comprueba que tomar la propiedad
  de una fuente conteste `STATUS_NOT_SUPPORTED`, que era el comportamiento de
  D62 antes de esta rebanada. Con D62 el contrato nuevo es `STATUS_SUCCESS`, y
  el test se actualizo (si no, la regresion falla con **un fallo nuevo**).
- **Los eventos de la pantalla son de reinicio manual**: los dos avisos del
  handover pueden llegar seguidos (el compositor pierde la pantalla y la
  recupera en poco tiempo), asi que los eventos tienen que ser de reinicio
  manual, como el de "para", y no de reinicio automatico como el de "frame
  compuesto".
- **Los contadores del handover viven en la cabecera compartida**: el cliente
  escribe el descriptor del frame **sin vaciar la cabecera entera**, porque
  los contadores (`ScreenLostCount` y `ScreenGainedCount`) estan ahi. Un
  `ZeroMemory` del descriptor los borraria y la prueba no veria el handover.
- **El compositor cuenta los cambios, no el kernel**: el kernel solo avisa con
  `KeSetEvent`; el **contador** lo pone el compositor, porque el compositor es
  quien sabe cuando ha atendido el aviso. Por eso la prueba **sondea** los
  contadores con un timeout en vez de leerlos una vez.
- **El orden de los locks ya estaba establecido**: el lock del VidPn y el del
  compositor se toman en ese orden (lo hace el path de presentacion), asi que
  notificar al compositor con el lock del VidPn tomado no invierte nada.
- `boot/bootdata/livecd/nt6regtest.cmd` tiene finales de linea **CRLF**: se
  edita con un script que escriba `\r\n`.
- Nunca stagear `ntoskrnl/io/iomgr/rwverify.c` (fichero debris **sin
  trackear**): stagear ficheros explicitos, nunca `git add -A`.
- Documentacion **sin tildes** ni caracteres exoticos.

## 13. Rebanada E6.13 (D2): el layout NT 6.0 de `ETHREAD` y `EPROCESS`

### 13.1 Por que esta rebanada

El contrato de NT 6.0 (`docs/nt6/CONTRATOS-NT6.md`, C9) fija
`sizeof(ETHREAD) == 0x2A0` y `sizeof(EPROCESS) == 0x270`, que son los tamanos
de Windows NT 6.0. En este arbol los dos objetos eran **mas grandes**, y la
causa estaba medida: ReactOS guardaba el **tiempo de ciclo** del hilo en
`ETHREAD.CycleTime` (con `ETHREAD.CycleTimeHigh` en 32 bits) y el del proceso
en `EPROCESS.CycleTime`, mientras que Windows NT 6.0 lo guarda en
`KTHREAD.CycleTime` (con `KTHREAD.HighCycleTime`) y en `KPROCESS.CycleTime`.

Los tamanos medidos con sondas de compilacion del propio SDK (RosBE gcc, con
el `.rdata` del objeto leido con `objdump`):

| Objeto | Path NT 5.2 (el del kernel) | Path NT 6.0 | Windows NT 6.0 |
| --- | --- | --- | --- |
| `sizeof(KTHREAD)` | 0x1B8 | 0x1E0 | 0x1E0 |
| `sizeof(KPROCESS)` | 0x78 | 0x80 | 0x80 |
| `sizeof(ETHREAD)` | 0x290 | 0x2B0 | 0x2A0 |
| `sizeof(EPROCESS)` | 0x280 | 0x278 | 0x270 |

La diferencia del `ETHREAD` son 0x10 bytes (el par `CycleTime`/`CycleTimeHigh`)
y la del `EPROCESS` son 0x08 bytes (`CycleTime`): quitar el hack del path NT
6.0 deja los dos objetos **exactos**. Era la desviacion **D2** de
`docs/nt6/MATRIZ-SOPORTE.md`, y su receta estaba escrita en
`docs/nt6/CONTRATOS-NT6.md`: *"Eliminar esas dos desviaciones exige mover el
tiempo de ciclo a `KTHREAD`/`KPROCESS`, que es un cambio del kernel"*.

### 13.2 Que se implementa

**SDK**

- `sdk/include/ndk/ketypes.h`:
  - `KTHREAD` (la rama de `NTDDI_VERSION < NTDDI_LONGHORN`) gana `CycleTime` y
    `HighCycleTime` **al final** de la estructura (0x1B8 y 0x1C0). En la rama de
    Longhorn y superiores ya existian, con los offsets de Windows (0x10 y 0x18).
  - `KPROCESS.CycleTime` deja de depender del nivel de NDK: en las dos ramas
    queda en 0x78.
- `sdk/include/ndk/pstypes.h`: el bloque `__REACTOS__` con `CycleTime` y
  `CycleTimeHigh` desaparece del `ETHREAD`, y el de `EPROCESS.CycleTime`
  tambien. Los dos objetos quedan con el juego de miembros de NT 6.0.
- `sdk/include/ndk/tests/nt6/nt6_contracts_x86.c`: el probe de contrato pasa a
  `sizeof(ETHREAD) == 0x2A0` y `sizeof(EPROCESS) == 0x270`, y anade los
  offsets del tiempo de ciclo y los de los miembros clave de los dos objetos.

**Kernel** (`ntoskrnl/`)

- `include/internal/ke_x.h`: `KiReadThreadCycleTime()` y
  `KiWriteThreadCycleTime()` leen y escriben `KTHREAD.CycleTime` y
  `KTHREAD.HighCycleTime` (ya no hace falta el cast a `PETHREAD`).
- `ke/i386/thrdini.c` y `ke/amd64/thrdini.c`: el guardado del tiempo de ciclo
  al cambiar de contexto usa `OldThread->CycleTime` y `OldProcess->CycleTime`.
- `ke/thrdobj.c`: `KeQueryTotalCycleTimeThread()` lee `Thread->CycleTime`.
- `ps/process.c`: `PsQueryTotalCycleTimeProcess()` lee `Process->Pcb.CycleTime`.
- `include/internal/ntoskrnl.h`: los `C_ASSERT` fijan los tamanos del
  **contrato del kernel** (`KTHREAD` 0x1C8, `KPROCESS` 0x80, `ETHREAD` 0x290,
  `EPROCESS` 0x280) y los offsets del tiempo de ciclo.

**Prueba**

- `modules/rostests/kmtests/ntos_ps/` (nuevo): la suite propia
  `PsProcessLayout`, con el driver `PsProcessLayout_drv` y la parte de user
  mode `PsProcessLayout_user.c`.

### 13.3 La semantica y sus desviaciones

1. El tiempo de ciclo **vive en el `KTHREAD` y en el `KPROCESS`**, como en
   Windows NT 6.0, y el hack de ReactOS desaparece.
2. En el **path NT 6.0** (`NTDDI_VERSION >= NTDDI_LONGHORN`) los campos ya
   estaban en `KTHREAD`/`KPROCESS` con los offsets de Windows: ahi solo se
   borra el hack, y `ETHREAD` queda en **0x2A0** y `EPROCESS` en **0x270**,
   exactos.
3. En el **path NT 5.2** (con el que se compila el kernel, que usa
   `-DNTDDI_VERSION=0x05020400`) `KPROCESS.CycleTime` pasa a ser incondicional
   (offset 0x78, el mismo que en NT 6.0) y `KTHREAD` recibe `CycleTime` y
   `HighCycleTime` **al final** de la estructura: el layout de 5.2 tiene
   `MutantListHead` en 0x10, donde Windows NT 6.0 tiene el tiempo de ciclo, asi
   que en 5.2 no cabe en su sitio sin romper el resto de la estructura.
4. Los tamanos del **contrato NT 5.2** (el que ve el kernel) **no cambian**:
   `ETHREAD` sigue en 0x290 y `EPROCESS` en 0x280, porque el almacenamiento se
   mueve del `ETHREAD`/`EPROCESS` al `KTHREAD`/`KPROCESS` que van embebidos.
   Lo que cambia es `KTHREAD` (0x1B8 -> 0x1C8) y `KPROCESS` (0x78 -> 0x80).
5. El kernel **sigue guardando el tiempo de ciclo** con la misma semantica: el
   hilo suma sus ciclos al cambiar de contexto y el proceso los suma con
   `InterlockedAdd64`.

Desviaciones:

- **D64**: el **kernel** sigue usando el juego de miembros de NT 5.2 en
  `ETHREAD` y `EPROCESS` (0x290 y 0x280), porque se compila con el nivel de NDK
  de 5.2. El **contrato NT 6.0** (el NDK en el nivel de Vista) es exacto
  (0x2A0 y 0x270) y es el que comprueba la suite propia. Migrar el kernel al
  juego de miembros de Vista es otra rebanada.
- **D65**: en el path NT 5.2 el tiempo de ciclo esta **al final** del `KTHREAD`
  (0x1B8 y 0x1C0) y no en 0x10 y 0x18 como en NT 6.0, porque el layout de 5.2
  tiene `MutantListHead` en 0x10. El kernel usa el campo por nombre, asi que
  la semantica no depende del offset.

### 13.4 La prueba

La suite propia `PsProcessLayout` (kmtest, **0x600**):

- `modules/rostests/kmtests/ntos_ps/PsProcessLayout_drv.c`: el driver, en modo
  kernel, comprueba con `ok_eq_int` (**en tiempo de ejecucion**, para que el
  fallo sea un fallo de test y no un fallo de compilacion):
  - `sizeof(ETHREAD) == 0x2A0`, `sizeof(EPROCESS) == 0x270`,
    `sizeof(KTHREAD) == 0x1E0` y `sizeof(KPROCESS) == 0x80`;
  - `KTHREAD.CycleTime` 0x10, `KTHREAD.HighCycleTime` 0x18 y
    `KPROCESS.CycleTime` 0x78;
  - `ETHREAD.KeyedWaitSemaphore` 0x214, `ETHREAD.ImpersonationInfo` 0x228,
    `ETHREAD.RateControlApc` 0x23C, `ETHREAD.SpareUlong0` 0x25C,
    `ETHREAD.GrantedAccess` 0x25C, `ETHREAD.AlpcWaitSemaphore` 0x280 y
    `ETHREAD.ThreadName` 0x298;
  - `EPROCESS.ExceptionPort` 0xE8, `EPROCESS.RotateInProgress` 0xFC,
    `EPROCESS.HyperSpaceLock` 0xFC y `EPROCESS.Cookie` 0x268.
- `modules/rostests/kmtests/ntos_ps/PsProcessLayout_user.c`: la parte de user
  mode carga el driver, lo ejecuta y lo descarga.

El driver se compila con `-D_WIN32_WINNT=0x600`, o sea con el **nivel de
Vista** del SDK, que es el que define el contrato NT 6.0. Por eso la suite es
**solo de la linea 0x600**: en la build de 5.2 no existe.

Registro de la suite:

- `modules/rostests/kmtests/CMakeLists.txt`: `add_subdirectory(ntos_ps)`, el
  fuente de user mode y la definicion `KMT_PS_PROCESS_LAYOUT_TEST`.
- `modules/rostests/kmtests/kmtest/testlist.c`: la entrada
  `PsProcessLayout`.
- `boot/bootdata/livecd/nt6regtest.cmd` (**CRLF**): el bloque con el `if exist`
  del driver.

### 13.5 Criterios de aceptacion

1. Criterio de aceptacion **escrito antes** de la primera linea de codigo (en
   `/home/demox/orch/ESTADO-e6.md`).
2. **Build 0x600 limpio** (`ninja` y `ninja bootcdregtest`).
3. **Build 0x502 limpio** (`ninja` y `ninja bootcdregtest`).
4. **SDK**: el tiempo de ciclo en `KTHREAD`/`KPROCESS`, el hack fuera de
   `ETHREAD`/`EPROCESS` y el probe de contrato con los tamanos y los offsets
   nuevos.
5. **Kernel**: los cinco puntos de uso del tiempo de ciclo y los `C_ASSERT` de
   los tamanos del contrato del kernel.
6. **Suite propia `PsProcessLayout`** con **0 fallos** en la regresion 0x600.
7. **Registro de la suite** en `CMakeLists.txt`, en `testlist.c` y en
   `boot/bootdata/livecd/nt6regtest.cmd` (**CRLF**).
8. **Smoke 0x600**: `passed: true` (el kernel arranca con el layout nuevo).
9. **Regresion 0x600**: **91 suites**, la nueva con 0 fallos, `missing=[]`,
   `crashed=[]` y **27 fallos** de la linea base (mas el condicional
   conocido de `LockServiceDatabase`, que a veces aparece).
10. **Regresion 0x502**: **70 suites**, la suite nueva **no existe**,
    **27 fallos**, `missing=[]`, `crashed=[]`.
11. **Commits separados**: codigo con `[NT6] <resumen en espanol>` y
    documentacion en otro commit, con los hashes en
    `docs/nt6/HANDOFF-AI.md` seccion 3.4 y las desviaciones nuevas (D64 y D65)
    en `docs/nt6/MATRIZ-SOPORTE.md`.

### 13.6 Commit

- Codigo: `c8ff40abef9` `[NT6] Alinea el layout NT 6.0 de ETHREAD y EPROCESS moviendo el tiempo de ciclo al KTHREAD`.
- Documentacion: `[NT6] Documenta la rebanada del layout NT 6.0 de ETHREAD y EPROCESS`
  (hash en `docs/nt6/HANDOFF-AI.md` seccion 3.4).

### 13.7 Verificacion ejecutada

| Que | Como | Resultado |
| --- | --- | --- |
| Sondas del layout | `i686-w64-mingw32-gcc` con el SDK del arbol y `objdump -s` sobre el `.rdata` del objeto | path NT 6.0: `KTHREAD` 0x1E0, `KPROCESS` 0x80, `ETHREAD` **0x2A0**, `EPROCESS` **0x270**; path NT 5.2: `KTHREAD` 0x1C8, `KPROCESS` 0x80, `ETHREAD` 0x290, `EPROCESS` 0x280 |
| Build 0x600 | `ninja` en `/home/demox/build-nt6-regtest-nt6` | **limpio** |
| ISO 0x600 | `ninja bootcdregtest` | `bootcdregtest.iso` generado (sha256 `1c7b262f7be6ec18d2e2f6dd1d2321483bcfe8ca439eb6da4314cf0cb21af8b7`) |
| Build 0x502 | `ninja` en `/home/demox/build-nt6-regtest` | **limpio** (la suite nueva no se compila en 5.2) |
| ISO 0x502 | `ninja bootcdregtest` | `bootcdregtest.iso` generado |
| Smoke 0x600 | `python3 tools/nt6/smoke.py --iso .../bootcdregtest.iso --profile session --timeout 300 --json-out /tmp/opencode/e613/smoke600/smoke.json` | **PASS** (`passed: true`, version `6.0`, 115.0 s, `failures: []`) |
| Regresion 0x600 | `python3 tools/nt6/regtest.py --iso .../bootcdregtest.iso --two-stages --timeout 1200 --suite-timeout 240 --kdb-stack --json /tmp/opencode/e613/reg600b/reg.json` | **91 suites**, 8558 checks, **28 fallos**, `missing: []`, `crashed: []`: los 27 de la linea base mas el **1 condicional** de `LockServiceDatabase` (`*lpLockStatus->lpLockOwner`, el sintoma flaco del SCM, ~1 de 5 regresiones) |
| La suite nueva | el JSON de la regresion 0x600 | `PsProcessLayout`: **19 checks, 0 fallos** |
| Regresion 0x502 | `python3 tools/nt6/regtest.py --iso .../bootcdregtest.iso --two-stages --timeout 1200 --suite-timeout 240 --kdb-stack --json /tmp/opencode/e613/reg502/reg.json` | **70 suites**, 7796 checks, **27 fallos**, `missing: []`, `crashed: []` |

### 13.8 Las trampas de esta rebanada

- **El kernel y el contrato NT 6.0 usan ramas distintas del NDK**: el kernel se
  compila con `-DNTDDI_VERSION=0x05020400` (la rama de 5.2) y el contrato de
  NT 6.0 es el de la rama de Vista. Un cambio en el NDK tiene que tener en
  cuenta las dos: si solo se tocara la rama de Vista, el kernel se quedaria sin
  almacenamiento para el tiempo de ciclo.
- **`_WIN32_WINNT=0x600` es Vista y `0x601` es Windows 7**: el NDK tiene
  miembros distintos en los dos niveles (`KTHREAD` 0x1E0 en Vista y 0x200 en
  Windows 7, por ejemplo), asi que el driver de la suite tiene que compilarse
  con `0x600` para comprobar el contrato de NT 6.0.
- **Los `C_ASSERT` del kernel son del contrato de 5.2**: `sizeof(KTHREAD)` pasa
  de 0x1B8 a 0x1C8 y `sizeof(KPROCESS)` de 0x78 a 0x80, porque el tiempo de
  ciclo se mueve ahi. Los de `ETHREAD` y `EPROCESS` **no** cambian (0x290 y
  0x280), porque el almacenamiento se mueve dentro de los objetos.
- **La suite solo existe en la linea 0x600**: el driver se compila con el nivel
  de Vista del SDK, asi que en la build de 5.2 no se compila y la regresion de
  5.2 sigue con 70 suites.
- **Los asserts del probe de contrato no son el test**: el probe
  (`sdk/include/ndk/tests/nt6/nt6_contracts_x86.c`) solo se compila con
  `NT6_CONTRACTS=ON` (esta apagada en las dos lineas base), asi que la prueba
  que corre en la regresion es la suite de kmtest.
- `boot/bootdata/livecd/nt6regtest.cmd` tiene finales de linea **CRLF**: se
  edita con un script que escriba `\r\n`.
- Nunca stagear `ntoskrnl/io/iomgr/rwverify.c` (fichero debris **sin
  trackear**): stagear ficheros explicitos, nunca `git add -A`.
- Documentacion **sin tildes** ni caracteres exoticos.

## 14. Que sigue despues de la rebanada E6.13 (D2)

1. **El handover con el compositor (R4b, E6.11)**: **cerrado**. El
   compositor de `win32ss/dwm/milcore` recibe el frame, lo compone y devuelve
   la presentacion, y el miniport recibe la superficie ya compuesta. Lo que
   queda para que **el escritorio se dibuje por `dxgkrnl`** es la
   **superficie de redireccion de win32k**, que no existe (D56): GDI escribe
   directo al framebuffer del driver de display, asi que no hay todavia quien
   llene la seccion compartida con el escritorio.
2. **El ownership exclusivo real (R5, E6.12)**: **cerrado**. El kernel sabe
   quien tiene cada fuente en exclusiva, `CheckExclusiveOwnership` lo
   consulta (por el proceso que llama) y el handover de la pantalla con el
   compositor funciona: el compositor cede la fuente en exclusiva y la
   recupera cuando el cliente la suelta. Lo que queda es la comprobacion
   **entre procesos** (`D3DKMTCheckVidPnExclusiveOwnership`, D63), que
   necesita un syscall con parametros que este arbol no tiene.
3. **El layout NT 6.0 de `ETHREAD` y `EPROCESS` (D2, E6.13)**: **cerrado**.
   El contrato de NT 6.0 es exacto (0x2A0 y 0x270) y lo comprueba la suite
   propia `PsProcessLayout`. Lo que queda es la **migracion del kernel al
   juego de miembros de Vista** (D64): el kernel se compila con el nivel de
   NDK de 5.2, asi que su `ETHREAD` (0x290) y su `EPROCESS` (0x280) siguen
   siendo los de 5.2, y su `KTHREAD` (0x1C8) tiene el tiempo de ciclo al
   final (D65).
4. **La familia de procesadores que queda**, ya fuera de los grupos, los
   nodos, las relaciones, los avisos de hot-add, el DPC dirigido y el estado
   extendido: las de **contadores de hardware**
   (`KeQueryPerformanceCounter`, `KeQueryHardwareCounterConfiguration` y
   `KeSetHardwareCounterConfiguration`), y las de **timers** y **caches** del
   inventario completo. Con E6.8 cerrada, el inventario deprimido de la etapa
   (37 primitivas `Ke*` declaradas en `sdk/include/xdk/kefuncs.h` que el
   kernel no exportaba) tiene **veintitres** cerradas por las rebanadas E6.1
   a E6.8. Lo que queda de la familia de procesadores son los **contadores de
   hardware**.
5. **La maquina de estados de `IRP_MN_START_DEVICE`**, que quedo pendiente
   al cerrar la Etapa 5 (hoy `PiIrpStartDevice()` tira el estado que
   devuelve el driver y el propio codigo admite que Vista lo hace
   asincrono).
6. **El contrato de `IRP_MN_READ_CONFIG` / `IRP_MN_WRITE_CONFIG`** con el
   tamano de las listas CM de 32 y 64 bits (la macro `sizeofCmResourceList`
   de Vista no esta en el arbol).
7. **El inventario por driver**, que es el criterio de salida de la Etapa 5
   y que tambien necesita la Etapa 6: driver a driver, que IRPs maneja cada
   uno y que delta de Vista se le aplica.
8. **La siguiente rebanada de la cola** es **E6.14 (D4 + D13)**: los API sets
   sin destino y la activacion por defecto del manifiesto de `comctl32` v6.
