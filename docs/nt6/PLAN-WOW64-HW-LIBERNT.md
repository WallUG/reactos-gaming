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

## 11. Fase 2 de WoW64: recorrido completo de un proceso i386

Instrucciones de trabajo: `docs/nt6/CLAUDE-CODE-WOW64.md`. Referencia en cada subsistema: LiberNT (`ntos/ps`, `ntos/ke/amd64`, `dll/win32/wow64*`, `csrsrv`), adaptado al modelo NT5 del árbol (`PspCreateProcess`/`PspCreateThread`).

**Qué hay ahora.**

- **Build.** Un solo `ninja bootcd` amd64 configura y compila el build i386 anidado (`_wow64_i386`), valida los 18 PE32 y los instala en `reactos/SysWOW64`; `wow64.dll`, `wow64cpu.dll` y `wow64win.dll` van a `system32`. `ENABLE_WOW64` define `BUILD_WOW64_ENABLED` para todo el build amd64.
- **Kernel, procesos e hilos** (`ps/wow64.c`). En el arranque se localiza `\SystemRoot\SysWOW64\ntdll.dll` y su `RtlUserThreadStart`; cada proceso WoW64 la recibe por debajo de 2 GB y su dirección queda en `LdrSystemDllInitBlock` del `ntdll` nativo. Un hilo que ejecuta código de 32 bits tiene dos pilas (la nativa y la i386, en el TEB32 con `StackBase`/`StackLimit`/`DeallocationStack`) y el área de CPU (`WOW64_CPU_INIT`) en lo alto de la pila nativa, enlazada en `TlsSlots[WOW64_TLS_CPURESERVED]`. Entra por el cargador nativo, que lo pasa a wow64; un contexto i386 (`SegCs = 0x23`) o uno nativo con rutina por debajo de 2 GB crean hilos de 32 bits. `ThreadWow64Context`, `NtGet/SetContextThread` de hilos WoW64, `ProcessWow64Information`, depuración y terminación (las dos pilas se liberan cuando el código de 32 bits lo pide en `TEB32->FreeStackOnTermination`). `NtGetNextThread` real (lo usa wow64 al terminar el proceso). Las pruebas de abajo ejercitan la creación de procesos e hilos, `ProcessWow64Information` y la terminación; el get/set de contexto y la depuración están implementados pero no se han probado.
- **Kernel, CPU.** Las llamadas al sistema del `ntdll` i386 van por wow64cpu (`call fs:[0xC0]`, salto lejano a 64 bits y `SYSCALL` de 64 bits): es la ruta ejercitada. `KiSystemCallEntry32` (`SYSCALL` ejecutado en modo compatibilidad, solo en AMD) ya no hace `int 3`: construye un `KTRAP_FRAME` completo y desvía la llamada a la transición de wow64 (`TEB32->WOW32Reserved`, con el marco de `KiFastSystemCall`), o da `STATUS_ILLEGAL_INSTRUCTION` fuera de WoW64; ningún binario probado la usa, así que no está ejercitada. `SYSENTER` e `int 2e` no tienen entrada para modo usuario (MSR de `SYSENTER` sin configurar, vector 0x2E con DPL 0): deberían dar #GP al proceso; no probado. Descriptor del TEB32 (`KGDT64_R3_CMTEB`, una página) y recarga explícita de FS en cada cambio de contexto. `SYSTEM_SUPPORTED_PROCESSOR_ARCHITECTURES` y `NtQuerySystemInformationEx`.
- **MM.** `ZeroBits` con la semántica de Windows x64 (1..31 cuentan bits; un valor mayor es una máscara), también para vistas de imagen; `LdrRelocateImageWithBias` reubica PE32 en 64 bits; la vista LPC del cliente WoW64 queda por debajo de 2 GB.
- **ntdll nativo** (`ldr/ldrwow64.c`, `wow64.c`). En un proceso WoW64 el cargador nativo solo prepara el proceso (heap, TLS reservados para wow64, parámetros de 32 bits a partir de los nativos o al revés), carga `wow64.dll` y le pasa el hilo; las excepciones nativas pasan por `Wow64PrepareForException`.
- **Runtime** (`dll/win32/wow64*`, de LiberNT/Wine). Tabla de syscalls de ReactOS (323 de 324 servicios con thunk), redirección de ficheros, entorno de 32 bits, LPC: cada mensaje lleva su cabecera ensanchada y los del puerto CSR también el sobre CSR.
- **CSR** (`subsystems/csr/csrsrv/wow64.c`, tablas generadas por `tools/nt6/gen_csrwow64.py`). csrsrv marca los procesos WoW64, convierte los datos de cada API de BASESRV y CONSRV (y la conexión de CONSRV) entre los diseños i386 y amd64, captura los buffers de 32 bits y da a los clientes de 32 bits su `BASE_STATIC_SERVER_DATA` (con `SysWOW64`). La sección compartida de CSR va por debajo de 2 GB.
- **kernel32 amd64** crea procesos desde imágenes i386 (`PebAddressWow64` para BASESRV). **ws2_32** carga user32 bajo demanda: un programa de consola que llega a ws2_32 (a través de rpcrt4) no arrastra el gestor de ventanas.

**Fallos reales encontrados al ejecutar y corregidos** (cada uno, con LiberNT consultado primero):

1. `0x7E` en el arranque: `PspLocateWow64SystemDll` llamaba a `MmCreateSection` con `MaximumSize = NULL`, que `MmCreateImageSection` desreferencia.
2. El cargador nativo procesaba el TLS de la imagen PE32 al cargar `wow64.dll` (`LdrpInitializeTls` recorre todos los módulos): ahora salta las imágenes no nativas.
3. `RtlFindExportedRoutineByName` sin prototipo en `ntdll`: el puntero devuelto se truncaba a 32 bits (salto a `0xFFFFFFFF9864CDA0`).
4. Corrupción del heap nativo: el `RtlSetEnvironmentVariable` de ReactOS crece el bloque de entorno dentro de su región de memoria virtual, y el runtime le daba copias hechas en el heap. Las copias son ahora regiones propias (`RtlDestroyEnvironment`).
5. El runtime escribía `EnvironmentSize`/`EnvironmentVersion`/`LoaderThreads` (diseño Windows 10) en bloques de parámetros NT 5.2, encima de la primera cadena (el directorio actual quedaba `\u04d0\0\reactos\`).
6. `LPC_SECTION_WRITE/READ` de Wine tienen `ULONG ViewSize`; en x64 `PORT_VIEW`/`REMOTE_PORT_VIEW` usan `SIZE_T`. El kernel leía una vista de tamaño 0 y no la mapeaba: CSR recibía direcciones sin delta.
7. `NtGetNextThread` era un stub con éxito falso: bucle infinito al terminar el proceso.
8. `0x7F` (#SS) intermitente: en AMD, `SYSRET` deja en SS los atributos del SS nulo que deja una interrupción desde modo usuario; el código de 32 bits, al que wow64cpu llega con un salto lejano que no recarga SS, fallaba en su primer acceso a la pila. Se recarga SS con `KGDT64_R0_DATA` en el cambio de contexto (como LiberNT y Linux), y un #SS de modo usuario es ya una excepción del proceso y no un bugcheck.

**Validado** (build `~/build-nt6-amd64`, Release; `ninja bootcd` sin fallos, log `/tmp/opencode/wow64-bootcd-final.log`). Banco: `tools/nt6/wow64live.py` arranca la `bootcd.iso` (entrada Live (Debug)) en `qemu-system-x86_64 -cpu qemu64 -M q35 -m 2048 -smp 2` con un disco FAT como C: y escribe los comandos en Ejecutar. Evidencia: `/tmp/opencode/wow64-evidencia/` (serie, capturas y el disco con las salidas).

- El escritorio amd64 y sus procesos nativos arrancan; ningún `Fatal System Error` en todo el recorrido.
- `cmd /k %SystemRoot%\SysWOW64\cmd.exe /c echo wow64-ok`: la consola muestra `wow64-ok` y vuelve al prompt (`01-after.png`, `z05.png`); redirigido a `C:\echo.txt` contiene `wow64-ok`.
- `tools/nt6/wow64/wow64test.c` (i386): `IsWow64Process`, `GetSystemDirectory` = `X:\reactos\SysWOW64`, `GetSystemInfo` (página 4096, máximo `0x7FFEFFFF`), cuatro hilos con TLS y códigos de salida, `VirtualAlloc/Query/Protect/Free`, fichero en C: (crear, escribir, leer, tamaño, borrar), registro (HKCU crear/escribir/leer/borrar, HKLM `ProductName`) y excepciones (violación de acceso por hardware y `RaiseException`, ambas manejadas): **0 fallos**.

**No funciona todavía / pendiente.**

- **GUI i386.** `tools/nt6/wow64/wow64gui.c` no llega a `main`: durante la inicialización de sus DLL (user32, gdi32) hay un salto a la dirección 0 y el proceso termina con `0xC0000142`; antes de eso no llega ninguna llamada a win32k (`wow64win` no registra ninguna). No se ha investigado más. Falta todo el lado gráfico: los thunks de `wow64win` (hoy cada servicio de win32k registra el fallo y devuelve `STATUS_NOT_IMPLEMENTED`), la conversión de la conexión de USERSRV, los callbacks de win32k a código de 32 bits y las estructuras compartidas de user32/gdi32 (`SERVERINFO`, tablas de handles), que en Windows se compilan para WoW64 con el diseño de 64 bits.
- E/S de fichero asíncrona desde código de 32 bits: el IOSB de 32 bits no se captura al hacer la petición (LiberNT: `IopCaptureUserIoStatusBlock`). La E/S síncrona funciona.
- Procesos de 64 bits creados desde código de 32 bits; `BASE_STATIC_SERVER_DATA` de 32 bits es una copia del arranque (no sigue cambios posteriores); claves `Wow6432Node` no creadas (la redirección cae en las claves compartidas); otros servicios NT6 que el runtime puede llamar siguen como stubs en `ntdll` (p. ej. `NtGetNextProcess`), aunque no están en las rutas ejercitadas.
- Banco: no hay todavía un sistema amd64 instalado; se usa la Live con un disco FAT. amd64 no arranca procesadores secundarios (`KeStartAllProcessors` sin implementar), así que `-smp 2` corre en una sola CPU.

## 12. Fase 3 de WoW64: E/S asíncrona, Wow6432Node y procesos creados desde 32 bits

Mismo banco que la fase 2 (`tools/nt6/wow64live.py`, Live amd64 + disco FAT como C:, `-smp 2`). LiberNT consultado antes de cada subsistema; donde se ha separado de él se dice.

**E/S asíncrona desde código de 32 bits** (`64027930a7e`, `e018b7642e8`, prueba `146e7898a39`). Protocolo de Wine/LiberNT: el thunk marca el IOSB de 64 bits con `WOW64_IOSB32_TAG` y apunta al IOSB de 32 bits; el kernel lo captura al hacer la petición (`IopCaptureWow64IoStatusBlock`: `NtReadFile`, `NtWriteFile`, `NtDeviceIoControlFile`/`FsControl`, `NtLockFile`, `NtQueryDirectoryFile`, `NtNotifyChangeDirectoryFile`) y la finalización escribe un `IO_STATUS_BLOCK32` (`IRP_WOW64_IOSB32`). Al depurarlo apareció un triple fallo: la entrada de `SYSCALL` no guardaba `SegCs`/`SegSs` en el marco de trap; una APC de usuario que volvía por `IRETQ` cargaba un selector nulo. Ahora el marco lleva `KGDT64_R3_CODE|3`/`KGDT64_R3_DATA|3`. `wow64aio.c`: escritura y lectura solapadas, `ConnectNamedPipe` y `ReadFile` de tubería realmente pendientes, `ReadFileEx` con rutina de finalización: **0 fallos**.

**Vista de 32 bits del registro** (`44d02dc344f`, `45049b3ea2b`, `769b7602386`, `10872a52eb4`). `SOFTWARE\Wow6432Node` en el hive (`boot/bootdata/hivewow64.inf`, generado por `tools/nt6/gen_hivewow64.py`), con los datos de versión que escribe el kernel; las claves compartidas de la documentación de Microsoft (y `Classes`) son enlaces volátiles que el kernel crea en cada arranque (`CmpCreateWow64Links`, como LiberNT). `wow64reg.c`: vista de 32 bits de `CurrentVersion`, claves compartidas, una clave creada desde 32 bits queda en `Wow6432Node`, `KEY_WOW64_64KEY`/`KEY_WOW64_32KEY`, clases: **0 fallos**. syssetup y userenv (Program Files (x86), variables `ProgramW6432`...) compilan pero **no se han probado**: necesitan un sistema instalado.

**Procesos creados desde código de 32 bits** (`4018fee8c07`, `5a326cb44c2`, `efbc44eb3b5`, `8e6651bdd6f`, `ca97841f703`, `eecefd3c742`, `5fc3b34fa1e`, `7528fc2fe4d`). El primer intento siguió el modelo NT5 del árbol: kernel32 de SysWOW64 escribe los parámetros por el PEB y crea el hilo con un contexto i386, y para un hijo nativo la capa wow64 le daba un PEB32 de relleno y convertía los parámetros al crear el primer hilo. Funcionaba, pero LiberNT no lo hace así y se descartó. Ahora es como LiberNT:

- `NtCreateUserProcess` en el kernel (`ntoskrnl/ps/userproc.c`, adaptado de `ntos/ps/psuserprocess.c`). Abre la imagen con el token del llamante (`IO_FORCE_ACCESS_CHECK`), crea el proceso con `PspCreateProcess` y escribe los parámetros nativos y, para una imagen i386, también los de 32 bits por debajo de 2 GB. Después crea el primer hilo en `ntdll!RtlUserThreadStart`; en un proceso WoW64, `PspSetupWow64Thread` hace de él el hilo de 32 bits. Los atributos que este kernel no implementa devuelven `STATUS_NOT_SUPPORTED`.
- kernel32 de SysWOW64, bajo WoW64 (`TEB->WOW32Reserved`), crea todos los procesos con `NtCreateUserProcess` (`BasepCreateUserProcess`, con la consola y los handles de `BasePushProcessParameters`); la capa wow64 convierte los parámetros (`RtlCreateProcessParametersEx`, que era un stub) y el entorno nativo. El mismo camino crea hijos de 32 y de 64 bits.
- Diferencia con LiberNT: los handles estándar de un hijo que no hereda los duplica el kernel (`PS_ATTRIBUTE_STD_HANDLE_INFO`, como Windows). LiberNT ignora ese atributo y los escribe después desde kernel32, lo que desde 32 bits no alcanza a un hijo nativo (sus parámetros pueden estar por encima de 4 GB).
- Correcciones al revisar el código de LiberNT: la ruta de la imagen se copia a memoria del kernel antes de usarla; las cadenas del bloque de 32 bits no pueden desbordarlo aunque se solapen en el del llamante.
- `fa576b54ab4`: kernel32 amd64 también usa `NtCreateUserProcess` para imágenes i386. Conserva por separado el PEB nativo y el PEB32 para CSR; los datos de compatibilidad del PEB32 se escriben con el layout y el puntero de 32 bits, no con los de amd64. Las imágenes amd64 nativas conservan el camino anterior.

Validado sobre el árbol en `7528fc2fe4d` (`ninja bootcd` sin fallos, `/tmp/opencode/wow64-cup-final-build.log`; evidencia `/tmp/opencode/wow64-cup-final/`, salidas en `resultados.txt`; ningún `Fatal System Error`):

- `wow64spawn.c` (i386): i386 desde i386 (`wow64test`, 0 fallos; hijo con `PROCESSOR_ARCHITECTURE=x86`, `PROCESSOR_ARCHITEW6432=AMD64`), amd64 desde i386 (`native64.c`: `sizeof(void*)=8`, no WoW64, entorno `AMD64`), y los dos sin herencia de handles con la salida estándar duplicada por el kernel: **0 fallos**.
- `SysWOW64\cmd.exe /c C:\native64.exe hola`: el cmd de 32 bits arranca el programa de 64 bits con la salida redirigida.
- Regresiones en la misma sesión: `SysWOW64\cmd.exe /c echo wow64-ok`, `wow64aio` y `wow64reg` (0 fallos), un programa amd64 lanzado desde el cmd nativo.
- `ntoskrnl`, `ntdll` y `kernel32` compilan también en el build i386 (`~/build-nt6-i386-check`, `/tmp/opencode/wow64-cup-i386check.log`); de paso se arregló `ex/sysinfo.c`, que no compilaba en i386 desde `NtQuerySystemInformationEx` (`3f65af37b88`).
- Después, con `fa576b54ab4`, `kernel32` volvió a compilar en amd64 y en el build anidado i386, y se regeneró `bootcd.iso`. En `/tmp/opencode/wow64-64to32/`, el `cmd` nativo lanzó `wow64test` (0 fallos) y `wow64spawn` (0 fallos en 32→32, 32→64 y handles sin herencia); `SysWOW64\cmd.exe /c echo wow64-ok` y un hijo amd64 directo también pasaron. Sin `Fatal System Error`. Salidas: `resultados.txt`; serie: `serial.log`.

**No funciona todavía / pendiente.**

- **GUI i386**: sin cambios. `wow64gui.c` sigue terminando con `0xC0000142` durante la inicialización de sus DLL (comprobado otra vez en la última ejecución). Faltan los thunks de `wow64win`, la conexión de USERSRV, los callbacks de win32k y las estructuras compartidas de user32/gdi32.
- kernel32 **amd64** ya crea los procesos i386 con `NtCreateUserProcess`; las imágenes amd64 nativas todavía usan el camino NT5. Unificar estas últimas queda como alineación futura con LiberNT, no como bloqueo de WoW64.
- `NtCreateUserProcess`: sin mitigaciones, protección, jobs, lista de handles, afinidad ni clase de prioridad por atributo (devuelven `STATUS_NOT_SUPPORTED`; kernel32 fija la prioridad después). Un token de otra sesión se rechaza (el kernel no mueve procesos de sesión). `InitFlags` (IFEO, manifiesto, características prohibidas) se ignoran, como en LiberNT.
- Los datos de compatibilidad (shims) no llegan a un hijo de 64 bits creado desde 32 bits: su PEB queda fuera del alcance de kernel32 de 32 bits.
- Sin explicar: con el camino NT5 anterior, un `NtWriteVirtualMemory` a una dirección inválida acabó en bugcheck `0x1E` dentro del `ProbeForWrite` de `MiDoPoolCopy` en lugar de devolver un error; el SEH de esa función no lo capturó. Ese camino ya no se ejercita así, pero el fallo del kernel sigue ahí.
- `BASE_STATIC_SERVER_DATA` de 32 bits es una copia del arranque; otros servicios NT6 de `ntdll` siguen como stubs fuera de las rutas probadas; banco sin sistema amd64 instalado y una sola CPU efectiva (`KeStartAllProcessors` sin implementar).

## 13. Fase 4 de WoW64: GUI i386 (ventanas)

Punto de partida: `wow64gui.exe` terminaba con `0xC0000142` antes de `user32!DllMain`; con GDB se vio un salto a 0 desde `NtUserProcessConnect` de user32 (`call [0x7FFE0300]`, que vale 0 en amd64).

**Qué se hizo**, LiberNT consultado en cada paso:

- `d5e2b20e2ff`: los stubs de win32k de `win32ksys` y `win32u` se compilan con `WOW64_I386_RUNTIME` en el build anidado y van por `Wow64SystemServiceCall` (`jmp fs:[0xC0]`), como los de ntdll; user32 y gdi32 también reciben la definición. Comprobado en el comando generado y en el desensamblado de `_NtUserProcessConnect@12`.
- `6a53562c7a6`: el kernel exporta `PsGetProcessWow64Process`, `PsGetCurrentProcessWow64Process` y `PsGetProcessPeb32`.
- `65f9c46976b` (win32k) y `537293434e4` (user32/gdi32): port de los commits de LiberNT `f5d11347fee`, `51f4a599cc9`, `bb1d6288ce5` y `3c68f533c85`, más su `paint.c`. Incluye:
  - el `CLIENTINFO` del TEB32 sincronizado;
  - la tabla de handles de GDI también en el PEB32;
  - rutinas `ROS_*` para que la user32 de 32 bits pregunte a win32k en vez de leer `WND`/`SERVERINFO` de 64 bits;
  - tablas de procedimientos de cliente por proceso;
  - gdi32 con la disposición nativa de la tabla y del `DC_ATTR`.
- `478f9f7a73f`: csrsrv convierte la conexión de USERSRV (`USERCONNECT` de 0x124 a 0x240 bytes); sin ella `DllMain` de user32 devolvía `FALSE`.
- `d72e5e043f3`: `wow64win` pasa de tabla de stubs a thunks reales. Están adaptados de LiberNT a las firmas de esta win32k y comprobados con `C_ASSERT` contra los tipos nativos. Comprende:
  - **Servicios de arranque:** `NtUserProcessConnect`, `NtUserInitializeClientPfnArrays` y `NtGdiInit`.
  - **Clases, ventanas y mensajes:** clases, ventanas, `NtUserMessageCall` (con el `lParam` y `ResultInfo` convertidos), servicios de posición, DC, repintado y foco, y `NtGdiExtTextOutW`.
  - **Callbacks:** van por el PEB nativo (procedimiento de ventana, LPK, menús, cursores, iconos, carga de librerías…).
  - **Servicios sin thunk:** lanzan la excepción de stub en vez de devolver un valor falso.
- `0c34bc2ebbc`: `wow64gui` comprueba texto, visibilidad y destrucción, y acepta un tiempo de espera.

**Validado** (`7` commits sobre `d5e2b20e2ff`; `ninja bootcd` sin fallos; evidencia en `/tmp/opencode/wow64-gui-final/`: `resultados.txt`, `serial.log`, `ventana-wow64gui.png`; ningún `Fatal System Error`):

- `wow64gui.exe 12000` y `wow64gui.exe`: llegan a `main`, `RegisterClass` da un átomo, `CreateWindow` una ventana, `GetWindowText` = `wow64 gui`, `IsWindowVisible` = 1, `DestroyWindow` = 1 e `IsWindow` = 0 después. La captura muestra la ventana de 32 bits con su marco, el título (escrito por el callback LPK), los botones y su entrada en la barra de tareas. Ningún servicio ni callback sin thunk en la ejecución.
- Regresiones en la misma sesión: `wow64spawn` (32→32, 32→64, sin herencia: 0 fallos), `SysWOW64\cmd.exe` lanzando un programa amd64, `echo wow64-ok`, `wow64aio` y `wow64reg` (0 fallos), un programa amd64 desde el cmd nativo.
- win32k, user32, gdi32, csrsrv y ntoskrnl compilan también en el build i386 nativo.

**Después** (`16908455d5a`, `6cf2012bfbb`, `6fde17987dd`):

- **Port de LiberNT `2cf324d76cd`:** la user32 de 32 bits pregunta a win32k por `GetClassLong`/`GetClassWord`, `IsWindowUnicode`, `GetLastActivePopup`, `IsIconic`, `GetMenu`, las barras de desplazamiento e `IsDialogMessage`. Con eso, `DefWindowProc(WM_ERASEBKGND)` obtiene el pincel de la clase.
- **Thunks generados:** `tools/nt6/gen_wow64win.py` escribe `dll/win32/wow64win/generated.c` con 355 thunks de servicios cuyos argumentos solo hay que ensanchar, comprobados contra las exportaciones de la win32u de amd64. Esos argumentos son:
  - handles, con extensión de signo;
  - números y `FLOAT`;
  - punteros a datos con la misma disposición en i386 y amd64.

  `--report` lista los 330 servicios que quedan fuera y por qué; `--check` comprueba que el fichero está al día. CMake no lo regenera: hay que volver a ejecutarlo si cambian `ntuser.h`, `ntgdi.h`, `w32ksvc32.h`, `win32u.spec` o los thunks escritos a mano (todo `wow64_Nt*` de `user.c` y `gdi.c` tiene prioridad).

**Validado** (evidencia en `/tmp/opencode/wow64-gui-gen/`):

- `ninja bootcd` y el build i386 de win32k, user32 y gdi32 terminan sin errores.
- `wow64gui.exe 12000` da el mismo resultado que antes: átomo, ventana, texto, visible y destruida.
- `wow64spawn` y `wow64test` terminan con 0 fallos, y `SysWOW64\cmd.exe /c echo wow64-ok` funciona.
- Ningún servicio se quedó sin thunk durante la ejecución y no hubo `Fatal System Error`.

Falta ver en una captura, con la ventana abierta, que el área de cliente ya se pinta.

**Tercera tanda** (`eecdbeb22d5`..`0917d4e26ae`), LiberNT consultado en cada paso:

- **Fondo negro.** `WM_ERASEBKGND` sí llegaba a la ventana de 32 bits, tras `WM_NCPAINT`: lo muestra el registro de callbacks de `/tmp/opencode/wow64-callback-debug/serial.log`. El problema estaba en win32k. Con `WOW64_I386_RUNTIME`, `DefWindowProcA` delega en la `DefWindowProc` de win32k, que tomaba `COLOR_WINDOW+1` como el índice 6 (`COLOR_WINDOWFRAME`, negro). `eecdbeb22d5` porta LiberNT `16a129f17ca`: los fondos de las clases de sistema se guardan como índice de color y se resuelven con índice − 1 al borrar y al pintar el escritorio.
- **Exportaciones de win32u** (`875854e17a0`): los servicios que llaman la user32 y la gdi32 de 32 bits y no estaban exportados (monitores, `EnumDisplayMonitors`, `ChangeDisplaySettings`, `SetScrollBarInfo` y `GetFontFamilyInfo`).
- **USER a mano** (`3eb9cef5338`):
  - `RegisterWindowMessage`, `FindWindowEx`, `GetAtomName` y `UnregisterClass`;
  - `EnumDisplayMonitors` y `ChangeDisplaySettings`;
  - `SetCursorIconData`, con `CURSORDATA` y los fotogramas de los cursores animados, y `GetIconInfo`.
- **GDI a mano** (`f0120f40ee3`): `ExtGetObjectW` (`BITMAP`, `DIBSECTION`, `EXTLOGPEN` y `LOGBRUSH`), `CreateDIBSection` y `HfontCreate`.
- **Generador** (`32068008b69`): admite buffers planos de una lista por servicio y parámetro, `POINT` y `BLENDFUNCTION` por valor, `ARCTYPE` y más estructuras planas. Pasa a 397 thunks; la tabla tiene 473.
- **Ganchos** (`3301e7e95ad`, `7b3448661da`):
  - los callbacks `HOOKPROC` y `EVENTPROC`;
  - `CallNextHookEx` (LiberNT `80df049cf3f`, con la rutina privada `NOPARAM_ROUTINE_ROS_GETCURRENTHOOK`);
  - `SetWindowsHookEx`/`AW` y `SetWinEventHook`.

  El mensaje de `WH_CALLWNDPROC(RET)` va en `Extra`, donde lo deja este kernel; no se usan los desplazamientos alineados de LiberNT.
- **Por debajo de 2 GB** (`7135318539b`): en procesos WoW64, win32k usa `ZeroBits` 0x7FFFFFFF en:
  - la sección compartida de USER y la vista del escritorio;
  - la tabla de GDI y los pools de GDI;
  - `EngAllocUserMem` y la vista de los DIB con sección.

  Antes solo caían ahí por la colocación de abajo arriba; LiberNT tampoco lo garantiza.
- **Handles de GDI con signo** (`6dbde91c1cf`, LiberNT `6c037063801`). Un handle cuyo contador de reutilización llega a 0x80 tiene el bit 31. El kernel lo daba extendido con ceros, y la parte de 32 bits lo extiende con signo, así que `DeleteObject` fallaba con `ERROR_INVALID_HANDLE` al azar. Ahora el kernel también lo extiende con signo, como Windows.
- **Último error** (`0bde7fbdd1a`, como LiberNT `8b16d041f6c`): `EngSetLastError` escribe también el TEB32. Antes los errores de win32k no llegaban a `GetLastError` de 32 bits.
- **Pruebas** (`tools/nt6/wow64/`):
  - `wow64msg [tics]`;
  - `wow64gdi [ms]`, 43 comprobaciones de USER y GDI, que también compila para amd64 como referencia nativa;
  - `wow64hook`, 13 comprobaciones: cadena CBT con escritura de vuelta, `WH_CALLWNDPROC`, `WH_GETMESSAGE` y eventos.

**Validado** (evidencia en `/tmp/opencode/wow64-sx/`; `ninja bootcd` y el build i386 de win32k, user32, gdi32 y win32u sin errores):

- **Fondo de las ventanas:** `wow64gui` y `wow64msg` muestran el área de cliente blanca (`/tmp/opencode/wow64-msg/01-after.png` y `03-after.png`). `wow64msg` da `timer=3` (o 48), botón válido y `destroyed=1`, con el texto de `WM_PAINT` en la captura.
- **`wow64gdi`:** 0 fallos, en i386 (con y sin ventana abierta) y en amd64 nativo, con el mismo resultado:
  - `RegisterClass` repetido da 1410 en 32 bits;
  - una pluma con el bit 31 (`8030017E` en 32 bits, `FFFFFFFF80300173` en nativo) dibuja y se borra;
  - la captura `/tmp/opencode/wow64-gdi/01-after.png` muestra el DIB, `Ellipse`, `Arc`, `AlphaBlend`, el icono y el texto.
- **`wow64hook`:** 0 fallos. La cadena CBT llama a los dos ganchos, y el ancho 333 que pone el interior llega a la ventana; `WH_GETMESSAGE` deja `wParam`=99 y se reciben 2 eventos.
- **Regresiones:**
  - `wow64spawn` (32→32, 32→64 con y sin herencia), `wow64test`, `wow64aio` y `wow64reg` dan 0 fallos, y `echo wow64-ok` funciona;
  - Notepad amd64 se ve bien (`/tmp/opencode/wow64-sx/09-after.png`);
  - ningún servicio sin thunk y ningún `Fatal System Error`.

**Cuarta tanda** (`68e964de4b7`..`49fac345ff4`):

- `68e964de4b7`, `cd7bd49d915` y `870641ad777`: la user32 de 32 bits consulta a win32k menús, `SERVERINFO` e iconos; `SystemParametersInfo`, entrada y texto; `wow64ui` cubre esas rutas. `60e820da30d` añade los callbacks DDE, OBM, UMPD e IME, y `ae22e278406` incluye las DLL de carga diferida de GUI en `SysWOW64` y valida su cierre de imports.
- `49fac345ff4`: la cadena `WH_CALLWNDPROC(RET)` ya sigue a `NextObj` y actualiza también `pti->sphkCurrent`, como LiberNT `d2183f32311`. El thunk usa `NtUserMessageCall` con `FNID_CALLWNDPROC`/`FNID_CALLWNDPROCRET`, como la user32 nativa, y reconstruye el `lParam` de los mensajes con estructuras que cambian de tamaño.

**Validado** (evidencia final en `/tmp/opencode/wow64-hook-final/`):

- `WH_CALLWNDPROC` y `WH_CALLWNDPROCRET`: la cadena interior se ejecuta y devuelve 0x77 en amd64 nativo y en WoW64; la clase, la ventana y los demás ganchos siguen funcionando.
- `wow64msg` da `timer=48`, botón válido y `destroyed=1`; `wow64gdi` y `wow64ui` dan 0 fallos, y Notepad amd64 se ve bien. No hay `Fatal System Error`. El log conserva el aviso genérico `1 of 325 ReactOS syscalls have no WoW64 thunk`, pero no una llamada concreta fallida a un thunk durante estas pruebas.
- `RtlpImageNtHeaderEx` ya no aparece tras incluir las DLL de carga diferida de GUI.

**Pendiente actualizado:**

1. `WM_WINDOWPOSCHANGING`: `WINDOWPOS.cx` llega como 0 al gancho interior aunque `SetWindowPos` deja la ventana a 280 píxeles. Ocurre también en amd64 nativo, así que no es una conversión de WoW64. Hay que seguir la mutación del mensaje entre `co_WinPosDoWinPosChanging`, `co_WinPosDoNCCALCSize` y `co_HOOK_CallHooks`, sin tocar la cadena ya corregida.
2. Los thunks restantes de `gen_wow64win.py --report`, entrada avanzada, portapapeles, estaciones/escritorios y DirectDraw/D3D/D3DKMT.
3. `TranslateAccelerator` devuelve 0 también en amd64 nativo; es un comportamiento compartido de ReactOS, no un fallo específico de WoW64.
4. Lo anterior: atributos de `NtCreateUserProcess` sin soportar, el bugcheck 0x1E de `MiDoPoolCopy`, la copia de `BASE_STATIC_SERVER_DATA` y el arranque de APs en amd64.

## Inventario LiberNT y orden de ampliación

La comparación estática completa está en [WOW64-LIBERNT-INVENTARIO.md](WOW64-LIBERNT-INVENTARIO.md).
Separa las rutas que ya están portadas de las que solamente tienen nombres o
stubs en LiberNT y fija este orden: contexto/depuración/APC y memoria segura;
USER/GDI/IMM pequeños; Raw Input nativo y sus thunks; D3DKMT mínimo;
DirectDraw/D3D heredado; shims/atributos y aplicaciones; UMPD, SMP y 16-bit como
proyectos separados.

Tras fuentes y enumeración, la siguiente candidata es revisar el GDI restante no
D3DKMT, empezando por `NtGdiDescribePixelFormat`. Raw Input y D3DKMT no deben
empezarse solo copiando thunks: el primero sigue siendo stub nativo y el segundo
no tiene las exportaciones `win32u` necesarias en este árbol.

**Primera mejora del inventario** (`0f2b8a26731`):

- `NtGdiOpenDCW` captura la `UNICODE_STRING` antes de sondear y copiar su buffer,
  como LiberNT, para que otro hilo no pueda cambiar `Buffer`/`Length` entre ambas
  operaciones. No se importaron sus cambios DCE ni otros ajenos a esta captura.
- `SysWOW64` incluye ahora `win32u.dll`: sus stubs i386 ya usan la transición
  `TEB32->WOW32Reserved`, pero el módulo faltaba en el manifiesto. El build valida
  67 archivos PE32/i386 y `LoadLibrary("win32u.dll")` funciona en WoW64.
- `wow64gdi` añade ocho comprobaciones: `CreateDCW`, tecnología y cierre; carga y
  exportación de `win32u`; llamada directa a `NtGdiOpenDCW`, `dhpdev` y cierre; y
  rechazo de un buffer en 0x1. Usa `LoadLibrary`, porque gdi32 enlaza los stubs
  estáticos `win32ksys` y no garantiza que el DLL esté cargado.

**Validado** (evidencia en `/tmp/opencode/wow64-opendcw-final/`):

- `gdi64.exe` y `wow64gdi.exe` terminan con 0 fallos en sus 51 comprobaciones;
  `NtGdiOpenDCW("DISPLAY")` devuelve HDC y `dhpdev`, y el buffer inválido devuelve
  NULL en ambos modos sin bugcheck.
- `wow64msg` da `timer=48` y `destroyed=1`; `wow64ui` da 0 fallos. Notepad amd64
  sigue abierto con Aster en `05-after.png`, sin `Fatal System Error` ni errores
  de UXTHEME.

**Segunda mejora del inventario** (`284790ff8fb` y `dba3c1185dd`):

- Se añaden los cinco thunks IMM previstos y `NtUserValidateHandleSecure`, cuya
  ausencia impedía destruir el HIMC en la prueba. `wow64win` pasa a 498 thunks.
  La exportación nativa queda con un handle, como el prototipo real.
- `IMEINFOEX32` y su conversión se comparten con `IMMLOADLAYOUT`: 348 bytes en
  i386 y cola común de 344 bytes desde `ImeInfo`, comprobados con `C_ASSERT`.
- `QIC_ROS_CLIENTIMCDATA` devuelve datos solo al proceso dueño. Como LiberNT,
  `Imm32DestroyInputContext`, `ImmLockClientImc` e `ImmEnumInputContext` usan
  `NtUserQueryInputContext` en vez de leer punteros nativos de la tabla compartida.
- La prueba RED terminó con un fallo nativo por la exportación y siete en WoW64;
  el primer GREEN dejó dos por la tabla compartida. Tras corregir esas tres rutas,
  amd64 e i386 terminan con 0 fallos en `/tmp/opencode/wow64-ime-green2/`, incluso
  enumeración, destrucción y validación posterior del HIMC. GDI y UI también dan
  0 fallos, mensajes conserva `timer=48` y `destroyed=1`, y Notepad sigue abierto.
- El entorno no ofrece una `IMEINFOEX` válida: Get/Set devuelven `FALSE` en ambos
  modos y el round-trip positivo no se afirma como validado. El detalle RED/GREEN
  y los límites están en [WOW64-IME-TDD.md](WOW64-IME-TDD.md).

**Tercera mejora del inventario** (`3a80e6aca4b` y `46441a7e1a8`):

- Se añaden siete thunks de fuentes: `AddFontResourceW`, `EnumObjects`, `GetETM`,
  `GetFontFileData`, `GetFontFileInfo`, `GetFontRealizationInfo` y
  `GetRealizationInfo`. `wow64win` llega a 505 thunks y quedan 236 exclusiones.
- `EnumFonts` no es syscall aquí: `EnumFontsA/W` ya delega en
  `EnumFontFamiliesA/W`; no se añadió un thunk ficticio. Los cinco stubs nativos
  conservan su resultado y no se anuncian como funcionalidad terminada.
- `LOGBRUSH` convierte el hatch y `GetFontFileInfo` solo escribe `PSIZE_T` al
  tener éxito, dejando intacto el valor del invitado cuando el servicio falla.
- La prueba RED demostró que el borrado `FR_PRIVATE` también fallaba en amd64:
  win32k buscaba en la lista global. Se adaptó LiberNT para desenlazar antes de
  liberar y usar `PrivateFontListHead` para fuentes privadas.
- GREEN en `/tmp/opencode/wow64-font-green/`: `font64` y `wow64font` dan 0 fallos,
  alta y borrado privado pasan, `GdiRealizationInfo` devuelve tecnología 3 y
  `EnumFontsA` enumera 32 fuentes en ambos. GDI, IME y UI dan 0 fallos, mensajes
  conserva `timer=48` y `destroyed=1`, y Notepad sigue abierto en `07-after.png`.
- Los detalles y los límites de cobertura de los stubs están en
  [WOW64-FONT-TDD.md](WOW64-FONT-TDD.md).

**Cuarta mejora del inventario** (`c661fd4beba` y `0c101cdca8e`):

- Se añade el thunk de `NtGdiDescribePixelFormat`. `wow64win` llega a 506 thunks
  y quedan 235 exclusiones.
- `PIXELFORMATDESCRIPTOR` es plano y mide 40 bytes en ambas arquitecturas
  (`C_ASSERT`); el thunk solo ensancha HDC, enteros y puntero.
- RED en `/tmp/opencode/wow64-pf-red/`: i386 devuelve `0x80000100` en cinco
  comprobaciones; amd64 tiene 0 fallos. GREEN en
  `/tmp/opencode/wow64-pf-green/`: ambos dan 0 fallos, las regresiones de
  fuentes, GDI, IME, mensajes y UI pasan y Notepad sigue abierto.
- Límite: el display de QEMU no anuncia ningún formato de píxel (máximo 0), así
  que no se ejercitó la conversión de un descriptor real. Detalle en
  [WOW64-PF-TDD.md](WOW64-PF-TDD.md).
