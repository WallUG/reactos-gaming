# Plan WoW64 + hardware moderno + límite de RAM, tomando LiberNT como fuente

Fecha: 2026-12-08. Rama: `feat/nt6-wow64-hw`, creada desde `feat/nt6-integration`.
Fuente principal de comparación: `~/LiberNT` (HEAD `e810f7b6e88`, 2026-12-08; 112 733 commits; ver `AGENTS.md`).
Este documento recoge **lo medido**, no promesas. Lo no verificado está marcado como tal.

## 1. Conclusión corta

1. **WoW64 no puede existir en el kernel i386.** WoW64 consiste en ejecutar procesos de 32 bits sobre un kernel de 64 bits. Para tener WoW64 hay que tener un kernel amd64. LiberNT lo dice así: "WoW64 on every 64-bit target" (`AGENTS.md`).
2. **El límite de RAM tiene la misma solución.** LiberNT **no** implementa PAE en i386 (no hay rastro en `ntos/mm/arch/i386`; un commit suyo habla de "x86 kernel without PAE"). Su respuesta al límite de 4 GB es el kernel de 64 bits. Es decir, **la ruta amd64 resuelve a la vez WoW64 y la RAM** (y el espacio virtual de 2 GB que limita a Steam y a la GPU).
3. El árbol actual **compila para amd64 casi entero** con muy pocos arreglos (sección 3). Eso hace viable la ruta, pero la distancia hasta "un `bootcd` amd64 que arranque y ejecute procesos de 32 bits" sigue siendo de meses de trabajo de kernel, no de una noche.
4. La **receta de WoW64 de LiberNT** está identificada en 13 commits (sección 4). No se pueden aplicar tal cual porque nuestro kernel tiene otro modelo de creación de procesos (sección 5).

## 2. Qué trae LiberNT y qué falta aquí

| Pieza | LiberNT | Este árbol (`feat/nt6-integration`) |
|---|---|---|
| WoW64 de usuario | `dll/win32/wow64`, `wow64cpu`, `wow64win`, `wow64felix` (≈28 800 líneas, de Wine + thunks de ReactOS) | no existe |
| WoW64 en el kernel | commit `7aae83520c8` "[NTOS] Add kernel foundations for WoW64" (39 ficheros, +1745/−232) | solo andamiaje de marzo de 2026 tras `BUILD_WOW64_ENABLED` (selector `KGDT64_R3_CMTEB`, `IoIs32bitProcess`, `ProcessWow64Information` parcial) |
| Build i386 anidado para `SysWOW64` | `sdk/cmake/wow64.cmake` + `wow64_targets.cmake` + `wow64-validate.cmake` (commit `2795c544e40`) | no existe |
| Memoria | NVS, gestor de memoria nuevo en `ntos/mm` (amd64, i386, arm64…) | ARM3 (`ntoskrnl/mm/ARM3`), i386 sin PAE |
| USB 3 | `drivers/usb/usbxhci` (≈17 490 líneas) | no existe |
| NVMe | `drivers/storage/port/stornvme` (≈4 390 líneas) | no existe |
| SD/eMMC | `drivers/bus/sd` + `drivers/storage/port/sdport` + `miniport/sdhc` + `class/sffdisk`/`sffp_sd` (≈15 000 líneas) | no existe |
| Bus | `drivers/bus/{pci,pcix,acpi,reshub,inteli2c,vmbus,uefi}` | `pci`, `pcix`, `acpi`, `isapnp`, `pcmcia` |

## 3. Estado medido de la compilación amd64 de este árbol

Se configuró `~/build-nt6-amd64` (`-DARCH=amd64`, toolchain RosBE amd64 GCC 8.4.0). La configuración de CMake funciona sin tocar nada.

Fallos encontrados y corregidos en esta rama (commits `43661a15126` y `6df1fe95c7b`):

- `sdk/include/ndk/peb_teb.h`: `RTL_FLS_CALLBACK_INFO` se declaraba dos veces (esa cabecera se vuelve a incluir para el PEB/TEB explícito de 32 y 64 bits). Rompía **todo** el árbol en amd64 desde `genincdata`.
- `ntoskrnl/ps/kill.c`: bloque de liberación del estado FPU que solo existe en x86 (`Prcb->NpxThread`).
- `ntoskrnl/ke/processor.c`: `KfRaiseIrql`/`KfLowerIrql` (solo x86) cambiados por `KeRaiseIrql`/`KeLowerIrql`.
- `ntoskrnl/ke/bug.c`: `KdbgLastFaultInfo` solo lo definía el manejador de traps de i386.
- `ntoskrnl/ntoskrnl.spec`: `_chkstk` exportado en todas las arquitecturas.

Resultado: **`ntdll.dll`, `kernel32.dll`, `hal.dll` y `ntoskrnl.exe` de amd64 compilan y enlazan.**

Para el SEH de GCC en x86_64 hace falta el plugin del compilador, que necesita las cabeceras de `gmp`, `mpfr` y `mpc` del host. No hay `libgmp-dev` instalado; se extrajeron los `.deb` sin `sudo` en el directorio temporal del job y se usó `CPATH`. Para reproducirlo en limpio basta `sudo apt install libgmp-dev libmpfr-dev libmpc-dev`.

Build completa del árbol (`ninja -k 0`, 10 787 pasos) lanzada en segundo plano: ver el apartado "Resultado de la build completa" al final de este documento (se actualiza cuando termine). Hasta el paso 2 305 los únicos fallos eran **328 ficheros de `win32ss/dwm`** (el DWM propio del proyecto no es limpio en 64 bits).

## 4. La receta de WoW64 de LiberNT (commits)

Orden recomendado de aplicación (todos de Ahmed ARIF, 2026-07-21, salvo indicación):

1. `7aae83520c8` [NTOS] kernel foundations for WoW64 (PS, MM, KE, IO, EX, OB; `NtCreateUserProcess` con soporte de PEB32/TEB32, contexto WoW64, info classes, `NtContinueEx`, `QueueApcThreadEx`, reserve objects…). Añade `sdk/include/reactos/wow64shared.h`.
2. `a7b2abf568c` [WINE] Import WoW64 runtime support (50 ficheros, +25 592 líneas: `dll/win32/wow64*`).
3. `f1b708130a2`, `fd63813ea47`, `65b8b50b1b2`, `a9cc30ccef2` [WOW64] thunks específicos de ReactOS (`rossyscall.c`) y sus correcciones.
4. `9b981a1914a` [CSRSRV][BASESRV] WoW64 client support.
5. `89c16fd68d9` [KERNEL32] WoW64 process creation support.
6. `f5d11347fee` [WIN32SS] Support WoW64 GUI clients (win32k thunks).
7. `9cbb3073711` [BOOTDATA] SysWOW64 directory mapping.
8. `2795c544e40` [CMAKE] i386 WoW64 build orchestration (árbol i386 anidado, validación PE32, empaquetado en `SysWOW64`).
9. `39f13553a0f` [WOW64] relocaciones PE32 en `LdrRelocateImageWithBias`; `379e6bb05f3` `RtlWow64GetProcessMachines`.

Los parches están exportados en `~/.claude/jobs/3d71f79b/tmp/wow64patches/` (dependen del job; regenerables con `git format-patch -1 <hash>` en `~/LiberNT`).

## 5. Por qué no se aplican tal cual (hallazgos)

Se aplicó el parche 1 con `git apply --reject -C1` sobre una copia de trabajo (rama `feat/nt6-wow64-work`, commit WIP `a0dd7babbee`, **no compila**):

- 20 hunks rechazados en 10 ficheros. Varios se resolvieron a mano (`tag.h`, `sysfuncs.h`, `section.c` — máscara de ZeroBits para 32 bits, `virtual.c`, `procsup.c` — `MiCreatePebOrTebEx`, `MmCreatePeb32`, `MmCreateTeb` con TEB32). El resto, no.
- **Nuestro kernel no tiene `NtCreateUserProcess`.** Usa el modelo NT5 (`NtCreateProcess` + `NtCreateThread`, `kernel32` crea el proceso en dos pasos) con una capa de contratos NT6 por encima (KSE, `ntdll_vista`). El parche de LiberNT modifica `NtCreateUserProcess` para crear el PEB32, la pila de 32 bits, la pila del emulador y la estructura `WOW64_CPU_INIT`. Aquí habría que **portar esa lógica a `PspCreateProcess`/`NtCreateThread`** o implementar `NtCreateUserProcess`.
- **Tampoco existe `NtQuerySystemInformationEx`** en `ntoskrnl/ex/sysinfo.c`; el parche añade ahí `SystemSupportedProcessorArchitectures` (que usa `IsWow64Process2`).
- El cambio de contexto amd64 (`KiSwapContextResume`) ya tiene la gestión del TEB32 por GDT (`KGDT64_R3_CMTEB`, `KiReloadWow64Fs`); el parche de LiberNT es otra variante. Se **mantuvo la nuestra**.
- El entorno de pruebas: el kernel SMP i386 hoy salta un assert de planificador al arrancar bajo QEMU, y no hay un `bootcd` amd64 verificado todavía.

## 6. Drivers (PCIe, PCI, PnP, USB xHCI, SD/eMMC, almacenamiento)

Medido sobre el código de LiberNT:

- **`usbxhci`** es un *miniport de USBPORT* (`drivers/usbport/usbmport.h`, cabecera idéntica en ambos árboles: 0 diferencias). Pero `drivers/usb/usbport` difiere en 19 ficheros y ≈10 000 líneas, y `usbhub`/`usbd`/`usbccgp` también. Es decir, su pila USB está ampliada para USB 3. Portar xHCI = portar también esas ampliaciones. No se hizo.
- **`stornvme`** (4 388 líneas) es un miniport de **Storport**. Nuestro `storport` (3 328 líneas) es un esqueleto y le faltan 9 API que usa (`StorPortAcquireSpinLock`/`Release`, `AcquireMSISpinLock`/`Release`, `InitializeDpc`/`IssueDpc`, `GetMSIInfo`, `InitializePerfOpts`, `GetStartIoPerfParams`). Además usa las cabeceras `storport.h`/`srb.h` de LiberNT (8 174 y 1 220 líneas frente a nuestras 3 223 y 1 215), con tipos de Windows 8+ (`PSTOR_ADDRESS`, `SRBEXDATATYPE`) que **no** compilan con nuestro `NTDDI_VERSION`. Se copió el directorio y se comprobó: falla en las cabeceras, no en el driver. No se activó en el árbol. Licencia: LiberNT es GPL-3.0-or-later; este árbol mezcla GPL-2.0+; importar código exige revisar la compatibilidad.
- **SD/eMMC**: pila completa (`bus/sd`, `sdport`, `sdhc`, `sffdisk`, `sffp_sd`) con dependencias propias; no se evaluó el árbol de dependencias.
- **PCI/PCIe/PnP**: no se comparó con detalle. Pendiente.

El orden con mejor relación coste/beneficio: primero llevar `storport` a la API de Windows 8+, y después `stornvme`; xHCI requiere la ampliación de la pila USB.

## 7. Hoja de ruta propuesta (en orden)

1. **Terminar la compilación amd64 del árbol** (`win32ss/dwm` y lo que salga) y generar un `bootcd` amd64.
2. **Arrancar ese `bootcd` en QEMU x64** y llevarlo a un shell. Es el punto de decisión: si el kernel amd64 de este árbol no arranca, WoW64 no tiene base.
3. **Portar `NtCreateUserProcess`** (o su equivalente en `PspCreateProcess`) con PEB32/TEB32 y las pilas de 32 bits. Es la pieza que decide todo lo demás.
4. **Importar `dll/win32/wow64*`** y sus thunks, y el build i386 anidado para `SysWOW64`.
5. Probar con un proceso i386 trivial (`cmd.exe` de 32 bits) dentro del arnés de regresión (`tools/nt6/regtest.py`, imagen `bootregtest`), ya con QEMU `-M q35`.
6. Después: xHCI, NVMe y SD sobre amd64, donde las cabeceras de Windows 8+ ya son las nativas.

## 8. Resultado de la build completa (amd64)

`ninja -k 0` terminó: **10 453 de 10 787 pasos correctos, 334 fallos**, y por eso no se generó `bootcd.iso` amd64:

- 328 ficheros de `win32ss/dwm/milcore` (el DWM propio; no se investigó la causa).
- 5 ficheros de `drivers/wddm/dxgkrnl` (`dxgkrnlcb.c`, `dxgwvidpn.c`, `dxgwddm.c`, `dxgkrnl_stubs.c`, `dxgcompositor.c`): `C_ASSERT` de tamaño de estructura negativo en `ntdef.h:893`, es decir, el driver WDDM asume el diseño de 32 bits.
- `ntkrnlmp.exe` (kernel SMP): referencia sin resolver a `KeFlushSingleTb`, la función de TLB que se añadió para SMP i386 y que no existe en amd64.

El resto del sistema (todos los `dll`, `win32k`, `base`, controladores y herramientas) **compila para amd64**. El siguiente paso real es cerrar esos tres puntos y generar el `bootcd` amd64 para ver si arranca en QEMU x64.
