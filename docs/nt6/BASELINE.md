# Baseline NT 5.2 reproducible

Este documento fija la base NT 5.2 y la forma de verificarla antes de tocar
cualquier contrato NT 6.0. El objetivo de Etapa 0 es poder repetir el build,
arrancar la imagen y comparar artefactos sin depender de memoria o de fechas.

## Entorno

- Fuente: `/home/demox/reactos-gaming`
- Rama de trabajo: `feat/nt6-integration` (base `main`)
- RosBE-Unix: `/home/demox/RosBE` (GCC 8.4.0, CMake 3.17.2-ReactOS, Ninja)
- QEMU: `qemu-system-i386` con KVM cuando `/dev/kvm` es accesible
- Arquitectura: `i386`
- Tipo de build: `Debug`

## Configuraciones

| Nombre | `DLL_EXPORT_VERSION` | Contratos | Version de producto | Directorio |
| --- | --- | --- | --- | --- |
| `0x502` | `0x502` | NT 5.2 | 5.2.3790 | `/home/demox/build-nt6-502` |
| `0x600` | `0x600` | NT 5.2 por defecto | 5.2.3790 | `/home/demox/build-nt6-600` |
| `0x502-nt6` | `0x502` | NT 5.2 | 6.0.6002 | `/home/demox/build-nt6-502-nt6` |
| `0x600-contracts` | `0x600` | `NT6_CONTRACTS=ON` | 5.2.3790 | `/home/demox/build-nt6-contracts` |

`DLL_EXPORT_VERSION` selecciona el nivel de exports de las DLL, pero no cambia
`_WIN32_WINNT` de forma global. Los contratos NT 6.0 se activan por componente
con `NT6_CONTRACTS` para no romper la base.

## Comandos

Configurar 0x502:

```sh
export PATH=/home/demox/RosBE/i386/bin:/home/demox/RosBE/bin:$PATH
cmake -G Ninja -S /home/demox/reactos-gaming -B /home/demox/build-nt6-502 \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x502 \
  -DENABLE_ROSTESTS=1 -DENABLE_ROSAPPS=1 -DGENERATE_DEPENDENCY_GRAPH=ON
ninja -C /home/demox/build-nt6-502 bootcd -j8
```

Registrar baseline y smoke:

```sh
python3 tools/nt6/baseline.py --build-dir /home/demox/build-nt6-502 \
  --version 0x502 --smoke
```

Inventario:

```sh
python3 tools/nt6/inventory.py \
  --graph /home/demox/build-nt6-502/dependencies.graphml
```

Smoke directo:

```sh
python3 tools/nt6/smoke.py --iso /home/demox/build-nt6-502/bootcd.iso \
  --timeout 150
```

Configuracion con contratos NT 6.0 y version de producto 6.0:

```sh
cmake -G Ninja -S /home/demox/reactos-gaming -B /home/demox/build-nt6-502-nt6 \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x502 \
  -DNT6_PRODUCT_VERSION=ON -DGENERATE_DEPENDENCY_GRAPH=ON
ninja -C /home/demox/build-nt6-502-nt6 bootcd -j8
python3 tools/nt6/smoke.py \
  --iso /home/demox/build-nt6-502-nt6/bootcd.iso --timeout 150 \
  --expect-nt-version 6.0
```

Probe de contratos NT 6.0:

```sh
cmake -G Ninja -S /home/demox/reactos-gaming -B /home/demox/build-nt6-contracts \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x600 \
  -DNT6_CONTRACTS=ON
ninja -C /home/demox/build-nt6-contracts nt6_contract_probe
```

## Estado verificado

| Configuracion | Compila | Arranca a userland | Version NT reportada | Manifiesto |
| --- | --- | --- | --- | --- |
| `0x502` | si | si | 5.2 build 3790 | `baseline-0x502.json` |
| `0x600` | si | si | 5.2 build 3790 | `baseline-0x600.json` |
| `0x502-nt6` | si | si | 6.0 build 6002 | `baseline-0x502-nt6.json` |

El build de contratos (`0x600-contracts`, `NT6_CONTRACTS=ON`) no produce una
imagen: solo compila el probe `nt6_contract_probe`, asi que no tiene
manifiesto de baseline.

La version se lee de dos fuentes independientes: el recurso de version del PE
(`strings -el ntoskrnl.exe`) y la linea `NT version %lu.%lu build %lu` que el
kernel emite por serie en el arranque. El smoke comprueba la segunda con
`--expect-nt-version`.

Nota de comparabilidad: la imagen `0x502-nt6` se configuro con
`ENABLE_ROSTESTS=0` y `ENABLE_ROSAPPS=0` (para iterar rapido sobre el gate de
version), mientras que `0x502` y `0x600` los llevan activos. Por eso el tamano
de la ISO NT6 no es comparable con las otras dos. Los tres manifiestos
registran esas opciones en el bloque `config`.

## Criterio de arranque

El smoke se considera PASS cuando el serial contiene `BOOT DRIVERS LOADED` y al
menos un marcador de userland (`winlogon.exe`, `services.c`, `EventLog service`
o `sminit.c`), y no contiene `Fatal System Error`, `*** STOP`, `KeBugCheck`,
`Assertion failed` ni `kdb:>`.

El smoke requiere un build `Debug`: la version NT se lee de un `DPRINT1` que
solo existe en builds de depuracion. El manifiesto comprueba que el ISO del
smoke es el mismo que el ISO registrado (SHA256), de modo que un resultado
antiguo no se puede dar por bueno.

## Hallazgos de Etapa 0

- `mfplat` y `winedmo` importan `rtworkq` de forma incondicional, pero
  `dll/win32/CMakeLists.txt` solo construia `rtworkq` con
  `DLL_EXPORT_VERSION >= 0x603`. Los builds 0x502 y 0x600 fallaban al enlazar
  con `cannot find -llibrtworkq`. Se construye `rtworkq` siempre.
  **Delta en la base 0x502:** el modulo `rtworkq.dll` passa a formar parte del
  bootcd 0x502 (antes solo estaba en el build por defecto `0xA00`). El
  manifiesto `baseline-0x502.json` es la nueva referencia de artefactos.
- `ntoskrnl/include/sysfuncs.h` contiene 297 syscalls NT 5.2; `sysfuncs.lst`
  solo lista 296. `NtDrawText` esta en la cabecera y no en la lista. El
  inventario lo registra como discrepancia.
- Activar `_WIN32_WINNT=0x600` globalmente en este arbol produce 877 errores de
  compilacion (redefiniciones y `NTDDI_VERSION and _WIN32_WINNT mismatch`).
  No se adopta ese camino; los contratos se activan por componente.
- La infraestructura ABI existente `sdk/include/ndk/tests/winvista_x86.c`
  compila y pasa en 0x502 y 0x600. Se reutiliza como base de S1.1.
- El kernel rechaza un loader cuya version principal no coincida con la suya
  (`ntoskrnl/ex/init.c:781`). Con la version de producto 6.0, freeldr
  reportaba 5.2 y el sistema bugcheaba con `MISMATCHED_HAL`. En el build NT 6.0
  la configuracion de arranque pide `BootType=WindowsVista`
  (`boot/bootdata/CMakeLists.txt`), de modo que el loader *detecta* 6.0 y lo
  reporta; si la entrada de arranque pidiera otra version, el loader aborta
  con un error explicito en vez de mentir. La migracion completa del loader
  (paths VISTA) sigue siendo Etapa 5/6.
- El shim KSE "versionlie" no protege al driver NVIDIA en este arbol: el motor
  KSE no instala hooks de exportacion (`ntoskrnl/kse/kse.c:78` y `:115`), asi
  que el shim se registra pero no reescribe nada. En la variante NT 6.0 todo
  el sistema, incluido el driver, reporta 6.0.6002. La variante es un
  experimento; la base 0x502 sigue siendo la del target de gaming.

## Artefactos

Los manifiestos se guardan en:

- `docs/nt6/baseline-0x502.json`
- `docs/nt6/baseline-0x600.json`
- `docs/nt6/baseline-0x502-nt6.json`

Cada manifiesto incluye commit, configuracion, toolchain, SHA256 y tamano de
`bootcd.iso`, `ntoskrnl.exe`, `ntdll.dll`, `kernel32.dll`, `kernelbase_ros.dll`
y `win32k.sys`, ademas del resultado del smoke.
