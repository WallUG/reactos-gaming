# Spec — Integracion NT 5.2 -> NT 6.0 (Etapa 0 y 1)

## Objetivo

Preparar ReactOS para NT 6.0 sin romper la base NT 5.2: baseline reproducible,
inventario de componentes y contratos, contratos NT 6.0 verificables, y una
primera ruta de version de producto seleccionable en compilacion.

## Restricciones

- `main` no se modifica. Todo el trabajo vive en `feat/nt6-integration`.
- NT 5.2 sigue siendo el comportamiento por defecto.
- No se activa `_WIN32_WINNT=0x600` de forma global.
- Cada slice debe compilar y arrancar en QEMU antes de pasar al siguiente.
- Los contratos NT 6.0 se seleccionan por componente o por opcion de build.

## Slices

### S0.1 — Baseline reproducible, inventario y smoke

Entregables:

- `tools/nt6/baseline.py`: manifiesto de build (git, toolchain, config,
  artefactos con SHA256 y tamano).
- `tools/nt6/inventory.py`: inventario de targets, `.spec`, syscalls, grafo de
  dependencias y hotspots ABI.
- `tools/nt6/smoke.py`: arranque headless en QEMU con serial y clasificacion
  PASS/FAIL.
- `docs/nt6/BASELINE.md`, `docs/nt6/INVENTARIO.md`,
  `docs/nt6/baseline-0x502.json`.

Aceptacion:

- `bootcd` 0x502 compila.
- El smoke llega a userland sin bugcheck ni `kdb:>`.
- El inventario contiene targets, syscalls NT5/NT6, grafo y hotspots.

### S0.2 — Doble baseline 0x502 / 0x600

Entregables:

- `rtworkq` disponible para `DLL_EXPORT_VERSION >= 0x600` (lo requieren
  `mfplat` y `winedmo`).
- `docs/nt6/baseline-0x600.json`.

Aceptacion:

- `bootcd` 0x502 y 0x600 compilan.
- Ambos arrancan a userland.
- 0x502 no cambia de comportamiento.

### S1.1 — Catalogo de contratos NT 6.0 y probe ABI

Entregables:

- `docs/nt6/CONTRATOS-NT6.md`: diferencias verificadas NT 5.2 -> NT 6.0 con
  referencia a fichero/linea y forma de verificacion.
- `sdk/include/ndk/obtypes.h`: sin cambios de contrato en esta etapa; las
  formas NT 5.2 de los callbacks de object manager ya estan en
  `modules/rostests/kmtests/ntos_ob/ObTypes.hpp` y se replican en el probe.
- `sdk/include/ndk/tests/winvista_x86.c` y el nuevo
  `sdk/include/ndk/tests/nt6/nt6_contracts_x86.c`: probes de aridad, campos
  NT 6.0 (`TEB`, `PEB`, `KUSER_SHARED_DATA`) y layout actual de
  `OBJECT_TYPE_INITIALIZER`.
- Opcion `NT6_CONTRACTS` (default `OFF`) y helper `nt6_enable_contracts()`
  para activacion por componente.

Aceptacion:

- `ndk_tests` compila con 0x502 y 0x600.
- El probe NT 6.0 compila con `NT6_CONTRACTS=ON`.
- El `bootcd` 0x502 sigue arrancando.

### S1.2 — Version de producto NT 6.0 seleccionable

Entregables:

- Opcion `NT6_PRODUCT_VERSION` (default `OFF`).
- `sdk/include/psdk/ntverp.h`: 5.2.3790 por defecto, 6.0.6002 con la opcion.
- `DPRINT1` de la version NT reportada en arranque DBG.
- freeldr reporta la version de producto del kernel (`WinLdrSetExtensionVersion`),
  porque el kernel rechaza un loader con otra version principal.
- `docs/nt6/baseline-0x502-nt6.json`.

Aceptacion:

- Baseline reporta 5.2.3790 (resource + serial).
- Variante reporta 6.0.6002 (resource + serial).
- El shim KSE "versionlie" no protege al driver en este arbol (el motor no
  instala hooks de exportacion), asi que la variante NT 6.0 reporta 6.0 a
  todo el mundo, incluido el driver NVIDIA: la variante es un experimento y
  la base 0x502 sigue siendo la del target de gaming.
- Ambos `bootcd` arrancan a userland.

## Verificacion

```sh
ninja -C <build> bootcd
python3 tools/nt6/inventory.py --graph <build>/dependencies.graphml
python3 tools/nt6/baseline.py --build-dir <build> --version 0x502 --smoke
python3 tools/nt6/smoke.py --iso <build>/bootcd.iso --timeout 150
ninja -C <build> ndk_tests
```

## Evidencia

- `docs/nt6/baseline-0x502.json`
- `docs/nt6/baseline-0x600.json`
- `docs/nt6/baseline-0x502-nt6.json`
- `docs/nt6/INVENTARIO.md`
- logs de `nt6-smoke.json` y serial por slice

# Ronda 2 — KSE version lie, contratos NT 6.0 y primera vertical de Etapa 2

## K1 — KSE version lie por modulo del llamante

El shim "versionlie" no protegia al driver NVIDIA: el motor KSE de este arbol
no aplica las colecciones de exportacion (`KsepGetShimForDriver` es
`UNIMPLEMENTED_ONCE`) y el SDB no se parsea en runtime.

La mentira se decide ahora por el modulo del llamante:
`KseShouldLieToCaller()` busca el modulo cargado que contiene la direccion
del llamante y comprueba su nombre contra la lista de drivers exentos
(`nv4_mini.sys` por defecto, mas el valor de registro
`HKLM\SYSTEM\CurrentControlSet\Control\Kse\VersionLieDrivers` y la API
exportada `KseAddVersionLieDriver()`). `PsGetVersion()` y `RtlGetVersion()`
consultan esa funcion.

Aceptacion:

- El kernel y el kmtest compilan en 0x502 y en la variante NT 6.0.
- Test kernel-mode `PsGetVersion`: tras registrarse como exento, el driver
  recibe 5.2.3790.
- 0x502 y 0x600 arrancan a userland sin regresion.
- `docs/nt6/KSE-VERSIONLIE.md` documenta el alcance, los limites y los pasos
  de verificacion en el target de gaming.

## C1 — Layouts NT 6.0 en el NDK

`OBJECT_TYPE_INITIALIZER_VISTA` y `OBJECT_TYPE_INITIALIZER_VISTASP1` se
expresan en el NDK con los offsets exactos, y el probe los verifica. El
layout activo de ReactOS (0x4C, forma 5.2) se deja intacto: cambiarlo es
trabajo de Etapa 5/6.

Aceptacion:

- El probe compila con las nuevas aserciones.
- 0x502 y 0x600 compilan y arrancan sin cambios de comportamiento.

## E1 — Primera vertical de Etapa 2

`SetFileInformationByHandle` (kernel32) deja de ser un stub de version
0x600+ y se implementa sobre `NtSetInformationFile`, con test de API.

Aceptacion:

- El export existe con `DLL_EXPORT_VERSION >= 0x600` y no en 0x502.
- El apitest `SetFileInformationByHandle` compila y cubre `FileBasicInfo`,
  `FileEndOfFileInfo` y el error de clase no soportada.
- Las tres imagenes arrancan a userland.

# Ronda 3 — F2 contratos del kernel, F3 Etapa 2 (nucleo) y F4 compatibilidad

## F2/C2 — Layouts del kernel en el NDK

Uniones que mantienen el tamano y dan los dos nombres: `KTHREAD`
(`OtherPlatformFill`/`Iopl`), `KPROCESS` (`DirectoryTableBase`/`Unused0`/
`DirectoryTableBaseArray[2]`), `ETHREAD` (`SpareUlong0`/`GrantedAccess`) y
`EPROCESS` (`ExceptionPort`, `RotateInProgress`/`HyperSpaceLock`).

Las desviaciones que no se pueden unificar sin tocar el kernel (los campos
solo-ReactOS `ETHREAD.CycleTime` y `EPROCESS.CycleTime`, que hacen que las
estructuras sean 0x10 y 0x08 bytes mas grandes que en Windows) quedan fijadas
con aserciones en el probe y documentadas en el catalogo.

## F3/E2 — Etapa 2, nucleo de kernel32 y advapi32

- `SetFileInformationByHandle` (yadone en la ronda 2) mas
  `GetFileInformationByHandleEx` con `FileRenameInfoEx` y
  `FileNormalizedNameInfo` resueltos en modo usuario.
- advapi32: `ConvertSecurityDescriptorToAccessA/W` y
  `ConvertAccessToSecurityDescriptorA/W`, con el limite documentado de que no
  se expanden los grupos del fiduciario.
- kernel32: `EnumResourceNamesExA/W`, `EnumResourceTypesExA/W`,
  `EnumResourceLanguagesExA/W` y `CreateWaitableTimerExA/W`.

## F4/E3 — Compatibilidad

- Auditoria de API sets: la tabla comiteada estaba obsoleta (277 entradas
  apuntaban a `kernelbase.dll`, que en este arbol se llama
  `kernelbase_ros.dll`). Se aplica el mapa `REDIRECT_HOSTS` del generador.
  Detalle en `docs/nt6/APISETS.md`.
- Test con manifiesto de Windows 7 embebido que activa la redireccion
  (`modules/rostests/apitests/apisetredir/`).
- Inventario de los caminos de codigo que dependen de la version, en
  `docs/nt6/COMPORTAMIENTO-VERSION.md`: en la variante NT 6.0 toman el camino
  de Vista, que es lo correcto para un sistema que se declara Vista.
