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

## 8. Resultado de la compilación amd64 y primer arranque

**Build.** Con `milcore` (`-DDWM=OFF`) y `dxgkrnl` fuera de la build amd64 y con `KeFlushSingleTb` definida para amd64 (commit `26ec59ca9db`), `ninja -k 0` termina con **0 fallos** y `ninja bootcd` genera `~/build-nt6-amd64/bootcd.iso` (≈ 406 MB). Antes (con `milcore` y `dxgkrnl`): 10 453 de 10 787 pasos y 334 fallos.

**Arranque en QEMU x64** (`qemu-system-x86_64 -accel kvm -cpu qemu64 -M q35 -m 2048 -smp 1 -cdrom bootcd.iso`, puerto serie a fichero):

- FreeLoader carga el kernel amd64, el HAL ACPI detecta `RSDT/APIC/FACP`, aparece `BOOT DRIVERS LOADED`. **El kernel arranca y llega a modo usuario.**
- El primer proceso de usuario (smss) muere durante la inicialización de `ntdll.dll`, y el sistema acaba en `*** Fatal System Error: 0x00000071` (`SESSION5_INITIALIZATION_FAILED`, el arranque de la sesión falló) tras ≈ 640 excepciones repetidas.
- La primera excepción (primera oportunidad, escritura) es `0xC0000005` en `ntdll!RtlpInitializeHeap+0x5b` (`movb $1, 0xa(%rsi)`: cabecera del heap inicial). La memoria del heap no está confirmada/mapeada cuando `RtlCreateHeap` la escribe. Las siguientes (`RtlPcToFileHeader+0x3b`, lectura de `Peb->Ldr` nulo) son consecuencia: el despachador de excepciones se ejecuta antes de que el cargador exista, y se repite.
- **No se ha determinado la causa.** Candidatos, sin verificar: la asignación/confirmación de memoria de usuario en el MM amd64 (`NtAllocateVirtualMemory`/fallo de página sobre memoria confirmada), o una discrepancia de la inicialización del heap con el PEB amd64 de este árbol (`MmHeapSegmentReserve/Commit`).

Es decir: **el sistema base amd64 existe y arranca hasta el primer proceso**, pero todavía no ejecuta procesos de usuario. WoW64 empieza después de esto.

## 9. Resultado posterior de la depuración

**El heap inicial ya no falla.** La primera excepción no era un fallo del heap ni del VAD: `KiSystemCallHandler` reconstruía `KTRAP_FRAME` con `_AddressOfReturnAddress()` y leía un marco inválido. La llamada devolvía el identificador de la syscall y una base nula. Se corrigió en `9ede3d61e5b`: `trap.S` pasa el marco explícitamente en `RCX`, siguiendo la solución existente en LiberNT.

Después apareció `0x50` al destruir el primer proceso. El barrido diagnóstico añadido en `MmDeleteProcessAddressSpace` leía tablas recursivas y accedía a una dirección no mapeada. Se retiró ese barrido en `a8d17448244`; la liberación original del espacio permanece intacta.

La imagen resultante arranca `smss`, `csrss` y `winlogon`, y continúa con la inicialización del escritorio y de los servicios, sin `0x71` ni `0x50`. La siguiente fase vuelve a ser la del plan de la sección 7: PEB32/TEB32 y la creación de procesos i386, antes de importar `dll/win32/wow64*` y el build anidado para `SysWOW64`.

## 10. Fase 1 de WoW64: PEB32/TEB32 y detección por máquina de la imagen

Commit `52866875010`. Modelo NT5 del árbol (`PspCreateProcess`/`PspCreateThread`), con LiberNT como referencia (`ntos/ps/psprocess.c` `PspCreateWow64Process`, `ntos/mm/nt/ntprocess.c` `MmCreatePeb32`/`MmCreateTeb`). El runtime de 32 bits **no** se activa: `BUILD_WOW64_ENABLED` sigue sin definirse y no hay `SysWOW64`.

Qué hace:

- **Detección.** `PspCreateProcess`, tras `MmCreatePeb`, pide la información de imagen de la sección (`MmGetSectionImageInformation`, nueva en `mm/ARM3/section.c`). Si la máquina es `IMAGE_FILE_MACHINE_I386`, crea `WOW64_PROCESS` (`Peb`, `Machine`) y el PEB32. Solo en `_WIN64`.
- **PEB32.** `MmCreatePeb32` reserva una página por debajo de `MM_HIGHEST_USER_ADDRESS_WOW64` (2 GB). Copia los valores del PEB nativo, que ya incluyen las correcciones de la cabecera de la imagen. Vuelve a mapear las tablas NLS por debajo de 2 GB (zero bits 33) y apunta a ellas los dos PEB. Pone `WOW64INFO` (página, máquina nativa, máquina emulada) y detrás el array de heaps de 32 bits.
- **TEB32.** En un proceso WoW64, `MmCreateTeb` reserva el TEB nativo más el TEB32 en el mismo bloque, por debajo de 2 GB, con el TEB32 a `ROUND_TO_PAGES(sizeof(TEB))` (0x2000). `Teb->NtTib.ExceptionList` apunta al TEB32, como en Windows. El TEB32 tiene `Self`, `ClientId`/`RealClientId`, PEB32, `CurrentLocale` y `StaticUnicodeString`, y guarda en `GdiBatchCount` la dirección del TEB nativo. Además rellena `WowTebOffset` en los dos sentidos. `MmDeleteTeb` libera el bloque entero.
- **Consulta y liberación.** `ProcessWow64Information` devuelve la dirección del PEB32, o 0 para un proceso nativo; se retira el "two-part hack" con el centinela `1`. `PspDeleteProcess` libera `WOW64_PROCESS`.
- **`MmCreatePeb` con imágenes PE32.** En un kernel de 64 bits, `RtlImageNtHeader` devuelve la vista de 64 bits. Para una imagen PE32 se leían mal `Subsystem`, `Win32VersionValue` y la load config. Ahora se elige la vista según `OptionalHeader.Magic`. En i386 no cambia nada.

**Diseños.** Las cabeceras NDK de este árbol describen el PEB/TEB de NT 5.2 (`NTDDI_VERSION=0x05020400` en kernel y `ntdll`), pero el runtime de Wine/LiberNT usa el diseño de Windows 10/11. `sdk/include/reactos/wow64shared.h` fija lo que el runtime necesita encontrar:

- `WOW64INFO` va a `0x488` del PEB32 (`sizeof(PEB32)` de Windows 11 según `win11_x64.c` de LiberNT; el runtime hace `(WOW64INFO *)(peb32 + 1)`).
- `WowTebOffset` va a `0x180C` del TEB y a `0xFDC` del TEB32 (`sdk/include/ndk/tests/win10_x64.c` de este árbol).
- Medido con el compilador amd64: `sizeof(TEB)` es `0x17D8`, `sizeof(TEB32)` es `0xFBC` y `sizeof(PEB32)` es `0x230` en NT 5.2. Por eso esas posiciones quedan detrás de las estructuras y no pisan ningún campo; lo comprueban `C_ASSERT`. Los campos comunes coinciden con Windows 10 (`TlsSlots` `0x1480`/`0xE10`, `GdiBatchCount` `0x1740`/`0xF70`, `DeallocationStack` del TEB32 `0xE0C`).
- Al importar el runtime hay que traer también el `PEB32` con `ExtendedFeatureDisableMask` de `sdk/include/wine/winternl.h` de LiberNT: el de este árbol mide `0x480`.

**Validado:**

- `ninja ntoskrnl ntkrnlmp` en amd64 y en un build i386 aparte (`~/build-nt6-i386-check`): 0 errores.
- `ninja bootcd` amd64: 0 fallos.
- Arranque en QEMU x64 (`-accel kvm -cpu qemu64 -M q35 -m 2048 -smp 1`, 300 s): mismos mensajes que la referencia `/tmp/opencode/wow64-amd64-no-diag.log`. Aparecen `BOOT DRIVERS LOADED`, winlogon, `wkssvc`, `browser` y las extensiones del shell, sin `Fatal System Error`, asserts ni `kdb`. Evidencia: `/tmp/opencode/wow64-amd64-peb32.log`.

**No validado todavía.** La ruta i386 en sí: ningún proceso PE32 se ha creado aún en la imagen amd64.

**Pendiente (fase 2).**

- Prueba que cree un proceso desde una imagen PE32 (sección `SEC_IMAGE`, `NtCreateProcess`, hilo suspendido) y lea PEB32, `WOW64INFO` y TEB32 desde fuera.
- Pila de 32 bits del TEB32 (`StackBase`/`StackLimit`/`DeallocationStack`) y área de CPU del runtime (`TlsSlots[WOW64_TLS_CPURESERVED]`). En el modelo NT5 la crea quien llama a `NtCreateThread`.
- `SystemSupportedProcessorArchitectures` (no existe `NtQuerySystemInformationEx`).
