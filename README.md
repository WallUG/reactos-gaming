# ReactOS Gaming / NT6 — rama `feat/nt6-integration`

> Base ReactOS preparada para correr drivers WDDM de Windows Vista/7 sobre hardware real.
> **Estado actual (25 de noviembre de 2026)**: el driver propietario WDDM de NVIDIA 365.19
> (`nvlddmkm.sys`) **carga, pasa `DxgkDdiStartDevice`, win32k recibe la tabla de callbacks
> DDI, DirectX se activa, el sistema arranca hasta el escritorio** y **el driver ya enciende
> la salida de video**: el monitor tiene senal. La presentación de pantalla sigue por CPU
> (PRAMIN) porque la **GPU no puede leer la RAM del sistema** — bloqueo activo en el
> **Paso 15: `ROBUST_CHANNEL_GR_FAULT_DURING_CTXSW`** (`ErrorType=0x2c`).
>
> 📊 **Página de estado detallada:** [wallug.github.io/reactos-gaming-docs](https://wallug.github.io/reactos-gaming-docs) (porcentaje de avance, compatibilidad, hits por paso, bloqueos y próximos pasos).

- Upstream: `ReactOS-Longhorn-Initiative/reactos` (`Longhorn-ReactOS-Stable`, `328deb67`).
- Rama de trabajo: `feat/nt6-integration` — **380+ commits** por delante del upstream.
- HEAD: `9fad9f1af4a` (`[NT6] DxgKrnl: copiar UserCommandBuffer completo en DxgWddmRender para evitar 0xc00000e8`).
- Hardware validado: BIOSTAR H81MHV3, i3-4170 monoprocesador, **GT 710** (`10de:128b`),
  Realtek `10EC:8136`.

---

## Estado de Avance (resumen)

| Área | Avance | Estado | Detalle |
|------|--------|--------|---------|
| Driver NVIDIA 365.19 carga | 100% | ✅ | Todos los imports resueltos, llega a `DxgkDdiStartDevice`. |
| Escritorio funcional (por CPU) | 90% | ✅ | 1024x768x32, presentación por CPU vía PRAMIN, swizzle corregido. |
| GPU ejecuta comandos | 70% | ⚠️ | Fill y copia VRAM→VRAM dentro del rango mapeado (~192 KB). |
| GPU lee RAM del sistema | 10% | ❌ | Tabla de páginas de la apertura no llega a VRAM / TLB no invalida. |
| Presentación por GPU | 5% | ❌ | `SetVidPnSourceAddress`/`Present` devuelven 0x0 pero la GPU no escribe. |
| OpenGL ICD funcional | 0% | ❌ | `nvoglv32.dll` llega a `DxgkDdiRender` pero `Render #2` falla con `0xc00000e8`. |

Bloqueo actual: **Paso 15 — `ROBUST_CHANNEL_GR_FAULT_DURING_CTXSW`** (`ErrorType=0x2c`), VA `0xdbb865000` sin PTE en el VAS GPU durante el switch de contexto GR.

Ver detalle completo: [wallug.github.io/reactos-gaming-docs](https://wallug.github.io/reactos-gaming-docs)

## Documentacion (empieza por aqui)

| Documento | Para que sirve |
|---|---|
| **[`docs/nt6/ESTADO-ACTUAL.md`](docs/nt6/ESTADO-ACTUAL.md)** | **La fuente unica de verdad.** Estado vigente, reglas duras, diagnostico del crash, comandos, fixtures. Si cualquier otro documento lo contradice, este gana. |
| [`docs/nt6/CONTEXTO-DRIVER-NVIDIA.md`](docs/nt6/CONTEXTO-DRIVER-NVIDIA.md) | Traspaso tecnico del driver propietario NVIDIA: que se ha probado, que se ha descartado, donde mirar. |
| [`docs/nt6/CAMINO-PRESENTACION-WDDM.md`](docs/nt6/CAMINO-PRESENTACION-WDDM.md) | **Mapa del camino de presentacion GDI -> WDDM**, con referencias a fichero y linea. Es el mapa del bloqueo actual (la pantalla negra). |
| [`docs/nt6/INFORME-SCANOUT-NVIDIA.md`](docs/nt6/INFORME-SCANOUT-NVIDIA.md) | **El driver ya enciende la salida de video.** Informe de por que lo que escanea el motor de display no es la superficie que rellenamos. |
| [`docs/nt6/MENSAJE-PARA-CLAUDE.txt`](docs/nt6/MENSAJE-PARA-CLAUDE.txt) | Prompt listo para entregar a otro agente con el estado actual. |
| [`docs/nt6/PLAN-INTEGRACION-NT5.2-TO-NT6.0.md`](docs/nt6/PLAN-INTEGRACION-NT5.2-TO-NT6.0.md) | Plan teorico de migracion NT 5.2 -> NT 6.0 por etapas. |
| [`GAMING-CHANGES.md`](GAMING-CHANGES.md) | Registro del trabajo gaming previo: driver 353.62 via ICD OpenGL, fixes de frontera en GDI/win32k. |

### Bitacoras de etapas (historicas, leidas como "lo que se hizo en su momento")

| Documento | Etapa |
|---|---|
| [`docs/nt6/ETAPA2.md`](docs/nt6/ETAPA2.md) | APIs Win32/Vista de usuario |
| [`docs/nt6/ETAPA3.md`](docs/nt6/ETAPA3.md) | Servicios y subsistemas de usuario |
| [`docs/nt6/ETAPA4.md`](docs/nt6/ETAPA4.md) | Grafica (fases 4.1-4.6) |
| [`docs/nt6/ETAPA5.md`](docs/nt6/ETAPA5.md) | Propiedades de dispositivo (DEVPKEY) |
| [`docs/nt6/ETAPA6.md`](docs/nt6/ETAPA6.md) | E6.1-E6.27: API sets, ICD Vulkan, NDDI, INF, miniport WDDM 1.1 |
| [`docs/nt6/E6-18-MEDICION-NTDDI.md`](docs/nt6/E6-18-MEDICION-NTDDI.md) | Medicion del salto de layout del kernel NT5.2 -> NT6.0 |
| [`docs/nt6/ABI-DELTA-0601.md`](docs/nt6/ABI-DELTA-0601.md) | Informe del delta ABI |
| [`docs/nt6/E6-28-DUPLICATION.md`](docs/nt6/E6-28-DUPLICATION.md) | Deduplicacion de avisos BIOS del HAL |
| [`docs/nt6/E6-29-DRIVER-NVIDIA-CARGA.md`](docs/nt6/E6-29-DRIVER-NVIDIA-CARGA.md) | Resolucion de los imports del driver 365.19 que faltaban |
| [`docs/nt6/E6-30-MINIPORT-REAL-WDDM.md`](docs/nt6/E6-30-MINIPORT-REAL-WDDM.md) | Cronologia del enganche del miniport propietario al PDO real |

### Contratos, matriz e inventario

| Documento | Para que sirve |
|---|---|
| [`docs/nt6/CONTRATOS-NT6.md`](docs/nt6/CONTRATOS-NT6.md) | Catalogo C1-C14 de contratos entre NT5.2 y NT6.0 |
| [`docs/nt6/MATRIZ-SOPORTE.md`](docs/nt6/MATRIZ-SOPORTE.md) | Desviaciones D1-D79 y fases del plan |
| [`docs/nt6/INVENTARIO.md`](docs/nt6/INVENTARIO.md) | Inventario generado: targets, exports, syscalls, hotspots |
| [`docs/nt6/APISETS.md`](docs/nt6/APISETS.md) | Auditoria de API sets y redireccion a modulos |
| [`docs/nt6/NDDI-NEGOCIACION.md`](docs/nt6/NDDI-NEGOCIACION.md) | NDDI: DDI del miniport frente a ABI del kernel |
| [`docs/nt6/KSE-VERSIONLIE.md`](docs/nt6/KSE-VERSIONLIE.md) | Shim KSE que miente al llamante exento |
| [`docs/nt6/COMPORTAMIENTO-VERSION.md`](docs/nt6/COMPORTAMIENTO-VERSION.md) | Ramificaciones de user mode dependientes de `GetVersion()` |
| [`docs/nt6/WDDM-ROADMAP.md`](docs/nt6/WDDM-ROADMAP.md) | Roadmap R0-R7 hacia WDDM completo con GPU |
| [`docs/nt6/PLAN-NT60-REAL.md`](docs/nt6/PLAN-NT60-REAL.md) | Plan estrategico de NT6 real |
| [`docs/nt6/HANDOFF-AI.md`](docs/nt6/HANDOFF-AI.md) | Traspaso largo de las etapas anteriores (historico) |
| [`docs/nt6/ARQ-ORQUESTADOR.md`](docs/nt6/ARQ-ORQUESTADOR.md) | Orquestador multirol para el trabajo |

### Pruebas, banco y hardware

| Documento | Para que sirve |
|---|---|
| [`docs/nt6/BASELINE.md`](docs/nt6/BASELINE.md) | Baseline reproducible y procedimiento de smoke |
| [`docs/nt6/BASELINE-TESTS.md`](docs/nt6/BASELINE-TESTS.md) | Resultados acumulados de la regresion por suite |
| [`docs/nt6/REGTEST.md`](docs/nt6/REGTEST.md) | Manual del arnes de regresion instalado |
| [`docs/nt6/SESION-HW-GT710.md`](docs/nt6/SESION-HW-GT710.md) | Sesion fisica en la PC real: captura serie, checklist |
| [`docs/nt6/ARRANQUE-ETAPA4.md`](docs/nt6/ARRANQUE-ETAPA4.md) | Prompt de arranque de la fase de grafica |

---

## Reglas duras del terreno

Se aprendieron rompiendo cosas. No se saltan.

1. **Prohibido tocar el kernel para adaptar un driver de Windows.** Todo lo resoluble va en
   `drivers/wddm/dxgkrnl/` (la frontera DDI). Los headers compartidos
   (`sdk/include/ddk/dispmprt.h`, `xdk/cmtypes.h`, `ndk/cmtypes.h`) son terreno de minas.
2. **Prohibido poner trazas ni bloques SEH en los manejadores de excepciones del kernel**
   (`KiCheckForSListFault`, `KiTrap0EHandler`): rompen el contexto de excepciones y el sistema
   no arranca.
3. **La consola del kernel se silencia cuando el depurador toma el control.** El volcado del
   crash esta en `ntoskrnl/ke/bug.c`, en la rama que imprime `"*** Fatal System Error"`, porque
   ese `DbgPrint` si llega al puerto serie.
4. **Las ISOs se generan con `ninja <build> bootcd`**, nunca a mano con `xorriso`.
5. **Validacion obligatoria antes de la PC real**:
   `python3 tools/nt6/smoke.py --iso <iso> --timeout 180`.
6. **Nunca hacer `git add -A` a ciegas**: stagear solo lo que se ha revisado.

---

## Construccion

```bash
export PATH=/home/demox/RosBE/i386/bin:/home/demox/RosBE/bin:$PATH

/home/demox/RosBE-CI/bin/cmake -G Ninja \
  -S /home/demox/reactos-gaming -B /home/demox/build-gaming-debug \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x600 \
  -DNT6_PRODUCT_VERSION=ON -DNT6_NVIDIA_DRIVER=ON \
  -DENABLE_ROSTESTS=1 -DENABLE_ROSAPPS=1

ninja -C /home/demox/build-gaming-debug bootcd -j8
```

El cmake correcto es `/home/demox/RosBE-CI/bin/cmake` (3.17); el `cmake` generico del sistema
falla con `winnt.h` ausente. `-DNT6_NVIDIA_DRIVER=ON` mete el driver NVIDIA en la ISO y registra
su `.inf`; `OFF` lo quita.

### ISOs entregadas

| Fichero | Contenido | md5 |
|---|---|---|
| `/home/demox/bootcd-con-nvidia.iso` | Con el driver NVIDIA 365.19 | `69e3b8e7dda1123d654f1c9bddaade85` |
| `/home/demox/bootcd-sin-nvidia.iso` | Sin el driver | `4b4151a10fbe7e1eb93dd32b3b60c613` |

---

## Pruebas, banco y fixtures

### Scripts (`tools/nt6/`)

| Script | Para que sirve |
|---|---|
| `smoke.py` | **La validacion obligatoria.** Arranca una ISO en QEMU y clasifica el log serie. `--iso` `--timeout 180` `--memory 2048` `--smp 2` `--disk-size 1G` `--json-out` `--serial-log` `--keep` `--expect-nt-version` `--profile {boot,session}` |
| `regtest.py` | Regresion de suites en invitado headless. `--iso` `--timeout 300` `--json` `--two-stages` `--kdb-stack` `--suite-timeout 240` |
| `bench-nvidia.py` | Banco QEMU con `pci-testdev` presentado como GT 710 y control del prompt KDB. `--iso` `--disco` `--commands` `--break-rva` `--break-rvas` `--menu-downs 9` `--no-spc` `--follow-crash` |
| `bench-disk-sync.sh` | Copia el disco instalado de la maquina real a una imagen raw para el banco. `sudo bench-disk-sync.sh [DISPOSITIVO] [IMAGEN]` |
| `baseline.py` | Registra configuracion, artefactos, hashes y smoke de un build en un JSON. `--build-dir` `--version 0x600` `--smoke` |
| `inventory.py` | Inventaria targets, `.spec`, syscalls, dependencias y hotspots; regenera `INVENTARIO.md`. `--check` |
| `compare_sessions.py` | Compara dos logs de sesion por marcadores y clases de error. |
| `hwlog.py` | Analiza un log serie de la maquina real: suites, fallos, crashes, avisos kernel. |

### Herramientas forenses (fuera del kernel)

| Herramienta | Para que sirve |
|---|---|
| [`tools/nt6/forense/rwverify.c`](tools/nt6/forense/rwverify.c) | Diagnostico de coherencia de cache del MM: compara la lectura cacheada y la no cacheada de DLL del sistema, y verifica que los exports requeridos estan expuestos en el mapeo `SEC_IMAGE`. **No se compila ni se ejecuta**: esta documentado en [`tools/nt6/forense/README.md`](tools/nt6/forense/README.md), que explica como activarlo si el problema reaparece. |

### Fixtures

**No hay directorio `fixtures/`**: los datos de entrada del arnés estan repartidos.

| Fixture | Ruta |
|---|---|
| INF del arnes | `boot/bootdata/livecd/nt6regtest.inf` |
| CMD del arnes | `boot/bootdata/livecd/nt6regtest.cmd` (marca `NT6SUITE`, `NT6REGTEST-START`, `NT6REGTEST-DONE`) |
| INI de arranque | `boot/bootdata/bootcd_regtest_nt6.ini` |
| Baselines JSON | `docs/nt6/baseline-0x502.json`, `baseline-0x502-nt6.json`, `baseline-0x600.json`, `regtest-baseline.json`, `inventory.json` |
| Fixtures generales | `modules/rostests/testdata/`, `modules/rostests/tests/spec2def/testdata/`, `modules/rostests/apitests/dbghelp/testdata/` |

### El banco QEMU

`pci-testdev` de QEMU, presentado como GT 710, **reproduce el crash del driver** (el mismo
`nvlddmkm+0xAF384`). Con `--menu-downs 9` arranca desde el disco (con 8 no). El hardware falso
no tiene VBIOS.

---

## Media — juegos verificados

Deja tus capturas y clips en `docs/gaming/screenshots/` y `docs/gaming/videos/` y se veran en
esta tabla.

| Juego | Estado | Screenshot | Video |
|---|---|---|---|
| Halo Combat Evolved (fullscreen 800x600 -> restore 1366x768) | Jugable, salida limpia, 30–60 fps según draws | ![Halo gameplay](docs/gaming/screenshots/halo-gameplay.png) | [Halo gameplay](docs/gaming/videos/halo-gameplay.mp4) |
| Halo (menú / campaña) | 60 fps en escenas ~200 draws, ~30 fps con ~400 draws | ![Halo menú](docs/gaming/screenshots/halo-menu.png) | [Halo menú](docs/gaming/videos/halo-menu.mp4) |
| GTA San Andreas (vanilla, sin mods) | En validación — salida/teardown en prueba | ![GTA SA](docs/gaming/screenshots/gta-sa.png) | [GTA SA](docs/gaming/videos/gta-sa.mp4) |
| OpenGL teardown (`glteardown.exe`) | Repro crash `wglMakeCurrent` en estudio | ![glteardown](docs/gaming/screenshots/glteardown.png) | [glteardown](docs/gaming/videos/glteardown.mp4) |

> Si una imagen/video aun no existe veras un enlace roto — subelo con ese mismo nombre y listo.
>
> Estas capturas son del camino **353.62 via ICD OpenGL** (ver `GAMING-CHANGES.md`), no del
> camino WDDM propietario actual.

---

<p align=center>
  <a href="https://reactos.org/">
    <img alt="ReactOS" src="https://reactos.org/wiki/images/0/02/ReactOS_logo.png">
  </a>
</p>

---

<p align=center>
  <a href="https://reactos.org/project-news/reactos-0415-released/">
    <img alt="ReactOS 0.4.15 Release" src="https://img.shields.io/badge/release-0.4.15-0688CB.svg"></a>
  <a href="https://reactos.org/download/">
    <img alt="Download ReactOS" src="https://img.shields.io/badge/download-latest-0688CB.svg"></a>
  <a href="https://sourceforge.net/projects/reactos/">
    <img alt="SourceForge Download" src="https://img.shields.io/sourceforge/dm/reactos.svg?color=0688CB"></a>
  <a href="https://github.com/reactos/reactos/blob/master/COPYING">
    <img alt="License" src="https://img.shields.io/badge/license-GNU_GPL_2.0-0688CB.svg"></a>
  <a href="https://reactos.org/donate/">
    <img alt="Donate" src="https://img.shields.io/badge/%24-donate-E44E4A.svg"></a>
</p>

## Quick Links
[Website](https://reactos.org/) &bull;
[Official chat](https://chat.reactos.org/) &bull;
[Wiki](https://reactos.org/wiki/) &bull;
[Forum](https://reactos.org/forum/) &bull;
[JIRA Bug Tracker](https://jira.reactos.org/issues/) &bull;
[ReactOS Git mirror](https://git.reactos.org/) &bull;
[Testman](https://reactos.org/testman/)

## What is ReactOS?

ReactOS is an Open Source effort to develop a quality operating system that is compatible with
applications and drivers written for the Microsoft Windows NT family of operating systems.

The ReactOS project, although currently focused on Windows Server 2003 compatibility, is always
keeping an eye toward compatibility with Windows Vista and future Windows NT releases.

The code of ReactOS is licensed under [GNU GPL 2.0](https://github.com/reactos/reactos/blob/master/COPYING).

### Product quality warning

**ReactOS is currently an Alpha quality operating system.** This means that ReactOS is under
heavy development and you have to be ready to encounter some problems. Different things may not
work well and it can corrupt the data present on your hard disk. It is HIGHLY recommended to test
ReactOS on a virtual machine or on a computer with no sensitive or critical data!

## Building

To build the system it is strongly advised to use the _ReactOS Build Environment (RosBE)._
Up-to-date versions for Windows and for Unix/GNU-Linux are available from our download page at:
["Build Environment"](https://reactos.org/wiki/Build_Environment).

See ["Building ReactOS"](https://reactos.org/wiki/Building_ReactOS) article for more details.

To build a bootable CD image run `ninja bootcd` from the build directory. This will create a CD
image with a filename `bootcd.iso`.

## Installing

By default, ReactOS currently can only be installed on a machine that has a FAT16 or FAT32
partition as the active (bootable) partition. ReactOS Setup can format the partitions if needed.

Starting with 0.4.10, ReactOS can be installed using the BtrFS file system. But consider this as
an experimental feature and thus regressions not triggered on FAT setup may be observed.

See ["Installing ReactOS"](https://reactos.org/wiki/Installing_ReactOS) Wiki page or [INSTALL](INSTALL)
for more details.

## Testing

If you discover a bug in ReactOS search on JIRA first - it might be reported already. If not
report the bug providing logs and as much information as possible.

See ["File Bugs"](https://reactos.org/wiki/File_Bugs) for a guide.

## Contributing

We are always looking for developers! Check [how to contribute](CONTRIBUTING.md) if you are
willing to participate.

__Legal notice__: If you have seen proprietary Microsoft Windows source code (including but not
limited to the leaked Windows NT 3.5, NT 4, 2000 source code and the Windows Research Kernel),
your contribution will not be accepted because of potential copyright violation.

Also see the [media/doc](/media/doc/) subdirectory for some sparse notes.

## Code mirrors

The main development is done on [GitHub](https://github.com/reactos/reactos). We have an
[alternative mirror](https://git.reactos.org/?p=reactos.git) in case GitHub is down.

[coverity.badge]:   https://scan.coverity.com/projects/205/badge.svg?flat=1
[rosbewin.badge]:  https://img.shields.io/badge/RosBE_Windows-2.2.1-0688CB.svg
[rosbeunix.badge]: https://img.shields.io/badge/RosBE_Unix-2.2.1-0688CB.svg
[prwelcome.badge]:  https://img.shields.io/badge/PR-welcome-0688CB.svg

[coverity.link]:    https://scan.coverity.com/projects/205
[rosbewin.link]:    https://sourceforge.net/projects/reactos/files/RosBE-Windows/i386/2.2.1/
[rosbeunix.link]:   https://sourceforge.net/projects/reactos/files/RosBE-Unix/i386/2.2.1/
