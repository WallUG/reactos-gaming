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
