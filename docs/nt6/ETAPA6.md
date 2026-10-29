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
| Portar las diferencias pendientes de `ke`, `mm`, `ob`, `ps`, `io`, `ex`, `se` y `cm`, segun el inventario real | empezada | La primera rebanada (E6.1) implementa la numeracion de procesadores del kernel (`ke`): `KeGetProcessorNumberFromIndex` y `KeGetProcessorIndexFromNumber` (seccion 2) |
| Revisar llamadas de sistema, estructuras de procesos e hilos, gestion de memoria, sincronizacion y ABI de controladores | parcial | La ABI de controladores ya tiene su propio camino (`docs/nt6/CONTRATOS-NT6.md` y la Etapa 5). Las estructuras de procesos e hilos y la gestion de memoria del kernel siguen sin tocar |
| Integrar HAL, inicializacion, interrupciones y **gestion de procesadores** | parcial | E6.1 da la numeracion de procesadores. El HAL, la inicializacion y el camino de interrupciones siguen sin tocar |
| Arrancar primero en maquinas virtuales y configuraciones minimas | hecha | Toda la verificacion de esta etapa se hace con `qemu-system-i386` (`tools/nt6/regtest.py` y `tools/nt6/smoke.py`), sobre el LiveCD y sobre el sistema instalado |
| Activar progresivamente las funcionalidades nuevas, manteniendo una ruta de inversion mientras sea viable | parcial | Cada API nueva del kernel se exporta con `-version=0x600+`, asi que el conjunto de exportaciones de 5.2 no cambia y la variante de 5.2 sigue siendo la ruta de inversion |

El inventario deprimido de la etapa sale del contraste entre las cabeceras
del XDK del arbol (`sdk/include/xdk/kefuncs.h`) y el `.spec` del kernel
(`ntoskrnl/ntoskrnl.spec`): hay 37 primitivas `Ke*` declaradas para modo
kernel que el kernel **no exporta**, y la mayoria son de la familia de
procesadores y de afinidad que Windows 7 introdujo con los grupos de
procesadores.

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

## 3. Que sigue despues de la rebanada de numeracion

La familia de procesadores y de afinidad es el bloque mas grande que
queda del `ke`. El orden propuesto es:

1. **La enumeracion con grupos** (`KeGetCurrentProcessorNumberEx`,
   `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCountEx`,
   `KeQueryActiveGroupCount`, `KeQueryMaximumGroupCount`): la misma
   decision D23 (un solo grupo) aplicada a las cinco primitivas, y con la
   suite de la rebanada E6.1 como base.
2. **La afinidad por hilo** (`KeSetSystemAffinityThreadEx`,
   `KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread`,
   `KeRevertToUserGroupAffinityThread`): aqui hay estado por hilo y nivel de
   IRQL, asi que la rebanada tiene que incluir el contrato de transicion.
3. **La maquina de estados de `IRP_MN_START_DEVICE`**, que quedo pendiente
   al cerrar la Etapa 5 (hoy `PiIrpStartDevice()` tira el estado que
   devuelve el driver y el propio codigo admite que Vista lo hace
   asincrono).
4. **El contrato de `IRP_MN_READ_CONFIG` / `IRP_MN_WRITE_CONFIG`** con el
   tamano de las listas CM de 32 y 64 bits (la macro `sizeofCmResourceList`
   de Vista no esta en el arbol).
5. **El inventario por driver**, que es el criterio de salida de la Etapa 5
   y que tambien necesita la Etapa 6: driver a driver, que IRPs maneja cada
   uno y que delta de Vista se le aplica.
