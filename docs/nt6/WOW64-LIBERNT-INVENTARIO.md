# Inventario WoW64 pendiente frente a LiberNT

Comparación estática de `feat/nt6-wow64-hw` (`c1293c2717d`) con LiberNT
(`e810f7b6e88`). No es una afirmación de validación en ejecución. Las pruebas ya
realizadas están registradas en `PLAN-WOW64-HW-LIBERNT.md`.

## Medida de la brecha

- Los 420 thunks `wow64_Nt*` del runtime NT tienen el mismo conjunto de nombres
  en ambos árboles.
- `wow64win` contiene 492 thunks: 397 generados y 95 manuales. La tabla actual
  tiene 741 servicios; `gen_wow64win.py --report` deja 249 fuera del generador,
  incluidos servicios internos que no deben exponerse mecánicamente.
- Hay 151 nombres D3DKMT/Dxgk en LiberNT ausentes aquí. Nuestra `win32u.spec` no
  exporta actualmente `NtGdiDdDDI*` ni `NtDxgk*`, así que el primer bloqueo es
  nativo, no solamente la conversión de 32 bits.
- `SysWOW64` incluye 65 DLL i386 y `cmd.exe`; las pruebas del banco se copian con
  `wow64live.py --file` y todavía no forman parte del build anidado.
- `NtGdiOpenDCW`, los cuatro atributos GDI, los callbacks DDE/IMM básicos y las
  APC de `ReadFileEx` ya existen. No deben reabrirse como si faltaran.

Actualizaciones posteriores: `0f2b8a26731` deja 66 DLL i386 y `cmd.exe` al
agregar `win32u`; `dba3c1185dd` completa los cinco thunks IMM y
`ValidateHandleSecure`; `46441a7e1a8` añade los siete servicios de fuentes;
`0c101cdca8e` añade `DescribePixelFormat`. Hay 506 thunks (397 generados y 109
manuales) y 235 exclusiones restantes. La evidencia está en `WOW64-IME-TDD.md`,
`WOW64-FONT-TDD.md` y `WOW64-PF-TDD.md`.

Las tablas, prototipos y backends no son idénticos. Los porcentajes de nombres no
miden compatibilidad real y no justifican copiar archivos completos.

## Qué conviene tomar de LiberNT y en qué orden

### 1. Contexto, depuración, APC y memoria segura

Es la ampliación de mayor riesgo: un error puede derribar también procesos
amd64. Las referencias útiles son:

- `ntos/ps/amd64/psarchctx.c`: registros de depuración i386 y flags
  `CONTEXT_EXCEPTION_REQUEST`, `CONTEXT_SERVICE_ACTIVE` y
  `CONTEXT_EXCEPTION_ACTIVE`;
- `ntos/ps/psinfothread.c` y `psinfothreadset.c`: consulta y escritura de
  contexto;
- `ntos/dbgk/dbgreport.c`: notificación de carga de la ntdll i386;
- `dll/ntdll/ldr/ldrinit.c`: bloque de inicialización del loader y depuración
  remota;
- `ntos/ke/exceptsvc.c`: `NtContinueEx` y entrega de APC;
- `ntos/mm/nt/ntsection.c`: comprobación de arquitectura al mapear imágenes.

Destinos principales: `ntoskrnl/ps/wow64.c`, `ps/query.c`, `ps/thread.c`,
`dbgk/dbgkutil.c`, `dll/ntdll/ldr/ldrwow64.c`, `dll/win32/wow64/unavailable.c`,
`mm/ARM3/virtual.c` y `mm/ARM3/section.c`.

Antes de ampliar esta superficie hay que reproducir y corregir el bugcheck 0x1E
de `MiDoPoolCopy` y crear pruebas 64↔32 de suspensión, get/set context,
DR0–DR7, APC anidada, continuación y accesos inválidos. La APC básica de
`wow64aio` no valida todos esos casos.

**No copiar:** la MM NVS de LiberNT ni `PsWrapApcWow64Thread`, que también es un
TODO sin wrapper real en LiberNT.

### 2. USER/GDI/IMM pequeños y seguros

- Endurecer `NtGdiOpenDCW` en `win32ss/gdi/ntgdi/dclife.c`: el thunk ya existe en
  `wow64win/gdi.c`, pero el servicio nativo vuelve a leer el buffer de
  `pustrDevice` después de sondearlo. LiberNT captura primero la estructura en
  `subsystems/win/win32k/gdi/ntgdi/dclife.c`.
- Portar los cinco thunks IMM con layout distinto: `NtUserBuildHimcList`,
  `NtUserGetImeHotKey`, `NtUserGetImeInfoEx`, `NtUserSetImeInfoEx` y
  `NtUserLoadKeyboardLayoutEx`. `IMEINFOEX` cambia de tamaño. **Resueltos en
  `dba3c1185dd`**, junto con la dependencia `ValidateHandleSecure` y las rutas
  compartidas necesarias para enumerar y destruir contextos.
- Revisar los 12 GDI no D3DKMT presentes en LiberNT: fuentes, `DescribePixelFormat`,
  `DrawStream`, `EnumFonts`, `EnumObjects`, `GetETM`, ficheros de fuente,
  `ResetDC`, `SetMagicColors` y `StartDoc`. **Fuentes resueltos en `46441a7e1a8`**;
  `EnumFonts` no es syscall y ya usa la ruta de familias. **`DescribePixelFormat`
  resuelto en `0c101cdca8e`**; quedan por revisar `DrawStream`, `ResetDC`,
  `SetMagicColors` y `StartDoc`.
- Continuar con portapapeles y estaciones/escritorios usando
  `OBJECT_ATTRIBUTES32`, no punteros nativos reinterpretados.

Cada caso necesita una prueba nativa y otra WoW64, con `C_ASSERT` de tamaños y
offsets cuando cambie la estructura. Ningún thunk nuevo debe devolver éxito sin
llamar al servicio real.

### 3. Raw Input de abajo arriba

Los seis servicios siguen siendo stubs nativos en `win32ss/user/ntuser/ntstubs.c`.
Tener un thunk generado no añade funcionalidad.

LiberNT aporta `user/ntuser/rawinput.c`, `hidinput.c`, `inputhold.c` y la
integración con input, colas y destrucción de objetos. El orden seguro es:

1. estado, registro, enumeración e información nativa;
2. thunks de registro/listas/info;
3. `WM_INPUT`, `GetRawInputData` y `GetRawInputBuffer` con
   `RAWINPUTHEADER32` y alineación comprobada;
4. HID, hotplug, lectura asíncrona y cleanup;
5. touch/DPI avanzado solo después de lo anterior.

**No copiar como prueba de soporte:** el thunk `wow64_NtUserGetRawInputBuffer`
de LiberNT no traduce él mismo el buffer y depende de otro contrato con el
kernel.

### 4. D3DKMT mínimo viable

LiberNT tiene 106 wrappers en `wow64win/d3dkmt.c` y 49 más en `gdi.c`, pero no es
una implementación terminada que se pueda importar en masa. El orden propuesto:

1. exportar solo servicios nativos existentes y probados en `win32u.spec`;
2. enum/open/close adapter y create/destroy device/context;
3. create/open/destroy allocation/resource y lock/unlock;
4. Present y sincronización básica;
5. GPU VA, paging queues, residency, hardware queues y swapchains.

Los descriptores, arrays y punteros anidados necesitan conversión manual,
rollback de salidas y pruebas de punteros inválidos. Las referencias de pruebas
más útiles son `modules/rostests/apitests/d3dkmt/d3dkmt_badptr.c`,
`d3dkmt_capture.c`, `d3dkmt_alloc.c`, `d3dkmt_present.c` y
`d3dkmtnt/nestedptr.c`.

**No copiar:** stubs nativos que devuelven cero, tokens Present no soportados,
`CreateBundleObject` incompleto ni las rutas antiguas que suman
`NumAllocations + sizeof(*ptr)` en vez de multiplicar. Mantener el diseño
NVIDIA/amd64 actual y su fallback; no adaptar la API a otro stack gráfico.

### 5. DirectDraw/D3D heredado y DLLs DirectX i386

Faltan conversiones para `PDD_*`, `D3DNTHAL_*`, listas de handles y estructuras
anidadas: surfaces, blt/lock, `GetDriverInfo`, contextos D3D, draw primitives,
DVP y MoComp. LiberNT tampoco tiene una capa WoW64 completa de referencia para
esta ruta.

Diseñar los thunks aquí y ampliar `wow64_targets.cmake` por cierres pequeños:
`ddraw`, `d3d8thk`, `d3d8/d3d9`, `dxgi`, `dxdiagn`, `opengl32` y dependencias
reales. La puerta es una aplicación DirectDraw/D3D real, no la mera presencia de
exports.

### 6. Shims, atributos de proceso y aplicaciones SysWOW64

El problema de shims es que kernel32 i386 no puede escribir el PEB nativo del
hijo. `pShimData` debe escribirse desde el lado de 64 bits con datos capturados y
direcciones seguras. `ntos/ps/psshimcache.c` de LiberNT no resuelve ese problema.

Portar los atributos de `NtCreateUserProcess` por familias: handles/priority,
jobs, afinidad, mitigations/policies. Muchos casos de LiberNT dependen de su
scheduler, jobs y tokens; no trasladar `psuserprocess.c` completo.

Añadir `notepad`, `regsvr32`, `rundll32`, `dxdiag` y sus cierres solo cuando se
usan en una prueba. Adaptar los tests Wow64 de regsvr32/rundll32 y
`wow64_native_process.c` por separado.

### 7. UMPD, SMP y 16-bit como proyectos separados

- **UMPD:** callbacks y servicios nativos son stubs en ambos árboles. Requiere un
  broker de 64 bits tipo `splwow64` y protocolo serializado, no otro thunk.
- **SMP:** `KeStartAllProcessors` sigue sin implementar en amd64, por lo que
  `-smp 2` no prueba concurrencia real. La implementación de LiberNT depende de
  su MM, scheduler, AP trampoline, IPI y HAL. Mantener una CPU efectiva hasta
  tener una vertical slice SMP propia.
- **16-bit:** LiberNT no aporta NTVDM amd64. Nuestro `subsystems/mvdm` es una base
  distinta; empaquetado, VDM/LDT/V86 y CSR deben resolverse después de WoW64
  i386. Los layouts VDM de CSR no habilitan ejecución de 16 bits.

## Elementos que no deben sustituir nuestro código

- Nuestra entrada SYSCALL i386 y CSR están más desarrolladas que en LiberNT.
  LiberNT termina `KiSystemCallEntry32` en `KiInvalidOpcodeFault` y su CSR WoW64
  solo cubre unas pocas APIs.
- DDE QoS/impersonation y UMPD son stubs nativos en ambos árboles.
- `wow64felix` y CHPE/ARM64 emulan x86 en otras arquitecturas; no aportan nada a
  la ejecución i386 en modo compatibilidad amd64.
- No sustituir nuestro cache AppHelp por `psshimcache.c`, ni la MM, el scheduler,
  la numeración de syscalls o el bridge WDDM de LiberNT.

## Regla de aceptación común

1. Consultar LiberNT para la regla concreta, no importar el archivo entero.
2. Probar primero amd64 nativo y después i386 bajo WoW64.
3. Si falla en ambos, corregirlo como defecto nativo; si solo falla en i386,
  revisar thunk, layout y captura.
4. Añadir pruebas al build o documentar el binario y comando exactos del banco.
5. Mantener Notepad y el escritorio amd64, consola, procesos, memoria, E/S,
  registro, mensajes, GDI, menús y ganchos como regresiones obligatorias.
6. No ocultar asserts, bugchecks, servicios sin thunk ni resultados negativos.
