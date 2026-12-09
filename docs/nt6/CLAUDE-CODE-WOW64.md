# Implementar WoW64 completo en reactos-gaming

Trabaja en `/home/demox/reactos-gaming`, rama `feat/nt6-wow64-hw`. Responde en español. El objetivo es ejecutar aplicaciones i386 reales sobre el kernel amd64, no solo crear PEB32/TEB32 ni importar código que quede sin usar.

## Estado inicial

- El arranque amd64 funciona. No romperlo.
- `9ede3d61e5b`: el manejador de syscalls amd64 recibe `KTRAP_FRAME` explícitamente.
- `a8d17448244`: retirado un barrido inválido al destruir procesos.
- `52866875010`: detección de imágenes i386 y creación inicial de PEB32/TEB32/`WOW64INFO`.
- La ruta i386 de ese commit todavía no se ha ejecutado con un proceso real: no la des por validada.
- No existen todavía el runtime, `SysWOW64`, el build i386 anidado ni la entrada de syscall i386. `KiSystemCallEntry32` actualmente hace `swapgs; int 3`.
- `/tmp/opencode/Wow64Process-draft.c` es solo un borrador no validado; no lo uses como base sin revisarlo.

## Reglas obligatorias

1. Antes de modificar cada subsistema, lee su equivalente en `/home/demox/LiberNT`. No instrumentes durante horas antes de consultarlo.
2. LiberNT es referencia, no verdad completa: su `KiSystemCallEntry32` también termina en `KiInvalidOpcodeFault`. Identifica y completa esos huecos; no los copies como si fueran soporte funcional.
3. No uses `feat/nt6-wow64-work` como base y no mezcles `feat/nt6-integration`.
4. No cambies APIs para NVIDIA, no sustituyas NVIDIA por Mesa y no ocultes asserts de IRQL.
5. Commits `[NT6] <resumen>`, sin `Co-Authored-By`, sin emojis y sin `git add -A`; stage explícito.
6. ISOs únicamente con `ninja /home/demox/build-nt6-amd64 bootcd` o `bootcdregtest`.
7. No afirmes que algo funciona sin compilación o ejecución que lo demuestre. Registra logs en `/tmp/opencode`.
8. No te quedes días preparando una microprueba. Implementa primero el recorrido completo, con compilaciones de control, y después depura los fallos reales.

## Referencias principales de LiberNT

- Proceso y PEB32: `ntos/ps/psprocess.c`, `ntos/ps/psuserprocess.c`, `ntos/mm/nt/ntprocess.c`.
- Hilos, dos pilas y CPU area: `ntos/ps/psthread.c`, `ntos/ps/psthreadctx.c` y `PspCreateWow64CpuArea` en `psuserprocess.c`.
- ntdll de 32 bits: `ntos/ps/psstartup.c` (`PspLocateWow64SystemDll`, `PspMapWow64SystemDll`, `PsGetWow64SystemDll`).
- Transiciones CPU: `ntos/ke/amd64/{trap.S,context.c,except.c,kiinit.c}`.
- Runtime: `dll/win32/wow64`, `wow64cpu`, `wow64win`.
- Build anidado: `sdk/cmake/wow64.cmake`, `wow64_targets.cmake`, `wow64-validate.cmake`.
- Layouts compartidos: `sdk/include/libernt/wow64shared.h` y el PEB32 ampliado de `sdk/include/wine/winternl.h`.

## Implementación requerida

### 1. Terminar proceso e hilos WoW64

`NtCreateUserProcess` ya está implementado en `ntoskrnl/ps/userproc.c` y lo usa kernel32 de SysWOW64 para hijos de 32 y 64 bits; kernel32 amd64 también lo usa para imágenes i386. Conserva ese diseño, adaptado a `PspCreateProcess`/`PspCreateThread`, en vez de reintroducir el camino NT5 para procesos WoW64.

- Revisa y corrige la fase 1: PEB32, `WOW64INFO`, NLS y TEB32 deben quedar por debajo de 2 GB y con offsets correctos.
- Añade parámetros de proceso de 32 bits, incluidos `ProcessParameters`, command line, environment y strings normalizadas.
- Reserva pila nativa y pila i386 independientes. Inicializa en TEB32 `StackBase`, `StackLimit` y `DeallocationStack`.
- Crea el área de CPU en la pila nativa y enlázala con `TlsSlots[WOW64_TLS_CPURESERVED]`.
- Conserva `WowTebOffset`, `GdiBatchCount`, `ExceptionList`, `Self`, CID y PEB32 coherentes.
- Implementa entrada i386 mediante wow64cpu/ntdll32, no directamente al entry point con un CONTEXT amd64.
- Completa conversión de contextos i386/amd64, `NtGetContextThread`, `NtSetContextThread`, `NtContinue`, APC y salida a usuario.

### 2. Completar transiciones de CPU y memoria

- Implementa la entrada syscall/sysenter i386, su trap frame y retorno; no dejes `int 3` ni stubs en la ruta usada.
- Configura selectores compatibles, FS/GS y la entrada GDT del TEB32 durante cada cambio de contexto.
- Despacha syscalls NT i386 con argumentos de 32 bits y excepciones correctas. Conserva intacta la ruta amd64 corregida.
- Revisa mapas de secciones, imágenes PE32 y límites de direcciones para que ningún puntero consumido por 32 bits quede truncado.
- Implementa `SystemSupportedProcessorArchitectures` y la variante `NtQuerySystemInformationEx` necesaria.

### 3. Importar el runtime completo

Importa y adapta `dll/win32/wow64`, `wow64cpu` y `wow64win`, incluidos specs, asm, recursos y dependencias.

- `wow64.dll`: inicio, transiciones y thunks NT, procesos, memoria, ficheros, registro, sincronización, ALPC y seguridad.
- `wow64cpu.dll`: contexto y paso entre código i386 y nativo.
- `wow64win.dll`: thunks User/GDI y callbacks de win32k. No generes stubs silenciosos que devuelvan éxito.
- Respeta los layouts NT 5.2 del sistema y las posiciones Windows 10/11 que el runtime Wine busca. No reemplaces globalmente el NDK: aísla el PEB32 ampliado que necesita el runtime.
- Localiza, mapea y consulta `\SystemRoot\SysWOW64\ntdll.dll` siguiendo `psstartup.c`; obtén `RtlUserThreadStart` de esa DLL.

### 4. Build i386 anidado y SysWOW64

Adapta `wow64.cmake` y su manifiesto al árbol actual.

- Un solo build amd64 debe configurar y compilar el subbuild i386 de la misma revisión.
- Instala `ntdll.dll`, DLLs y ejecutables i386 en `reactos/SysWOW64`; los DLL nativos WoW64 van en `system32`.
- Incluye inicialmente el cierre de imports necesario para `cmd.exe`, consola, kernel32, user32/gdi32 y sus dependencias. Amplía el manifiesto sin ocultar dependencias ausentes.
- Crea directorios, NLS, registro y empaquetado necesarios. El objetivo `bootcd` debe depender del runtime completo.
- Mantén `ENABLE_WOW64`/`BUILD_WOW64_ENABLED` coherentes entre CMake, kernel y código; nada de rutas compiladas pero desactivadas accidentalmente.

### 5. Integración del sistema

- Carga y resolución de DLLs desde `SysWOW64`, `System32` y `Sysnative` según corresponda.
- Redirección de ficheros y `Wow6432Node`; APIs para deshabilitar/revertir/redirigir FS.
- Información de procesos e imágenes, depurador, excepciones, TLS/FLS, terminación y limpieza de ambos stacks/TEBs.
- User/GDI y callbacks win32k de 32 bits. Después amplía a Direct3D/OpenGL i386 sin tocar el diseño NVIDIA.

## Orden de ejecución

1. Importa el build anidado y el runtime; deja todo compilando en amd64 e i386.
2. Completa proceso, hilos, mapeo de ntdll32, CPU area y transiciones.
3. Conecta syscalls NT y runtime hasta formar el recorrido completo de arranque de un proceso i386.
4. Añade win32k, redirecciones y parámetros del sistema.
5. Entonces compila `ntoskrnl`, `ntkrnlmp`, runtime y `bootcd`; depura los fallos observados en QEMU.

No pares el trabajo por perfeccionar una prueba mínima aislada, pero sí corrige los errores de compilación al aparecer. No declares éxito hasta ejecutar los criterios siguientes.

## Aceptación mínima

- El escritorio amd64 y los procesos nativos siguen arrancando sin bugchecks nuevos.
- Una imagen PE32 obtiene PEB32/TEB32 y parámetros correctos.
- `SysWOW64\cmd.exe /c echo wow64-ok` ejecuta y termina con ese mensaje.
- Un programa i386 crea hilos, usa TLS, memoria virtual, ficheros y registro, y maneja una excepción.
- Un programa GUI i386 básico crea una ventana.
- No quedan `UNIMPLEMENTED`, `int 3`, retornos falsos de éxito ni stubs en las rutas ejercitadas.

## Pruebas

Usa preferiblemente un sistema instalado con `C:` escribible y `tools/nt6/apprun.py`; no generes ficheros en el LiveCD `X:` de solo lectura ni pierdas tiempo con hotplug de discos. Para cada fallo, consulta primero LiberNT, instrumenta solo el punto concreto y retira la instrumentación antes del commit.

Entrega commits compilables, logs reales y una lista honesta de lo que funciona y de lo que falta.
