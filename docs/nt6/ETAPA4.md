# Etapa 4 — Subsistema grafico y componentes de plataforma

Plan de ejecucion de la Etapa 4 del plan maestro
(`/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md`, lineas 94-105).

Estado: **planificado, ninguna fase ejecutada todavia**.
Ultima actualizacion: ronda 6 (cierre de la ronda 5 de la regresion NT6).

---

## 1. Objetivo y alcance

El plan maestro define la Etapa 4 asi:

> portar las diferencias que requieren coordinacion entre modo usuario y
> modo kernel, sin sustituir todavia el kernel.
>
> - Adaptar `win32k` y las interfaces graficas que realmente difieran.
> - Actualizar PnP, energia, gestion de dispositivos y componentes de
>   configuracion.
> - Preparar los cambios necesarios en la pila de almacenamiento, red, audio y
>   dispositivos.
> - Evaluar por separado WDDM, los controladores modernos y las nuevas
>   capacidades de administracion de memoria.

La cuarta linea es la que origina este plan. **WDDM se evalua por separado**, y
este documento es esa evaluacion, convertida en un plan ejecutable.

### Lo que esta Etapa NO es

No es la implementacion de WDDM completo. DxgKrnl en Windows real es un kernel
grafico completo: propiedad de adaptadores, VidPn, paginacion de allocations,
colas de flip, objetos de sincronizacion, planificador de GPU, TDR. Eso es
trabajo de meses y pertenece a la escala de la Etapa 6 (migracion del kernel).

Lo que **si** es esta Etapa es: dejar la arquitectura de graficos en NT6 de
forma correcta y verificable, empezando por que exista un `dxgkrnl.sys` real
que se registre y un miniport que se enganche a el, hasta que las syscalls
D3DKMT tengan un proveedor honesto.

### Los tres puntos del plan que quedan fuera de este documento

El segundo y el tercer punto del plan (PnP/energia/dispositivos, y
almacenamiento/red/audio) son un eje **independiente** de los graficos y se
planean aparte. Este documento cubre solo el primer punto (win32k e interfaces
graficas) mas la evaluacion de WDDM. La lista de stubs abiertos y las
desviaciones conocidas siguen en `MATRIZ-SOPORTE.md` y `INVENTARIO.md`.

---

## 2. Decision de diseño: el driver `dxgkrnl` es 0x600-only

**El driver `dxgkrnl.sys` solo existe en las builds con
`DLL_EXPORT_VERSION=0x600`. No se compila ni se instala en las builds 0x502.**

Motivos:

1. La migracion va hacia NT 6.0. NT5.2 no necesita un kernel grafico WDDM, y
   meterlo solo genera trabajo de mantenimiento sobre una variante que ya es
   la linea base de comparacion.
2. El `.spec` del driver usa `-version=0x600+` en todas sus exportaciones, que
   es el mecanismo de versionado que ya usa el resto del arbol.
3. `sdk/include/ddk/d3dkmddi.h` pasa de 241 a 2083 lineas al portarse, y esa
   cabecera entra por `win32ss/pch.h`, que es el precompilado de **todo**
   win32k. Meter WDDM en la build 5.2 amplia el radio de impacto de un cambio
   de cabeceras precisamente en la variante que no lo necesita.
4. Mantiene las cuatro configuraciones con significado limpio: 0x502 es "el
   NT5.2 de referencia" y 0x600 es "el NT6.0 con WDDM".

Consecuencia practica: `sc start dxgkrnl` en una build 0x502 dara
"service does not exist". Es el comportamiento correcto y esperado.

### Donde queda el codigo del port

Todo lo que se porte en la Etapa 4 vive en el arbol comun, protegido por el
mecanismo de versionado existente:

| Pieza | Versionado |
| --- | --- |
| `drivers/wddm/dxgkrnl/dxgkrnl.spec` | `-version=0x600+` en cada export |
| `drivers/wddm/dxgkrnl/CMakeLists.txt` | `remove_definitions(-D_WIN32_WINNT=0x502)` + `add_definitions(-D_WIN32_WINNT=0x600)`, como el prototipo original |
| `drivers/CMakeLists.txt` | `add_subdirectory(wddm)` incondicional, pero el driver no produce artefacto en 0x502 |

Verificar en cada build que `system32/drivers/dxgkrnl.sys` aparece en el ISO
0x600 y **no** en el ISO 0x502.

---

## 3. Estado real de partida (verificado, no supuesto)

Todo lo de esta seccion se comprobó ejecutando comandos sobre el arbol, no
leyendo documentacion previa.

### 3.1 Lo que hay en `reactos-gaming` hoy

| Elemento | Ubicacion | Estado |
| --- | --- | --- |
| Tabla de syscalls GDI | `win32ss/w32ksvc32.h` | 742 entradas; 437 `Gdi*`; **57 `GdiDdDDI*`** |
| Implementacion kernel de D3DKMT | `win32ss/gdi/ntgdi/d3dkmt.c` | 55 `NtGdiDdDDI*`, **todas stub** |
| Implementacion kernel complementaria | `win32ss/reactx/ntddraw/d3dkmt.c` | 2 mas (`Create/DestroyDCFromMemory`), implementacion real. 55+2=57, la tabla cuadra |
| Exports user-mode | `win32ss/gdi/gdi32/gdi32.spec` | **60 exports `D3DKMT*`** con `-version=0x600+` |
| Emulacion user-mode | `win32ss/gdi/gdi32_vista/d3dkmt.c` | solo **8 de 60**; **52 caen en el stub del kernel** |
| `win32u.dll` | `win32ss/win32u/` | 375 exports `NtGdi*`, **0 `NtGdiDdDDI*`**, **nadie lo importa**; sus stubs usan `SyscallId=HEX(1000)` |
| `DxStartupDxgkInt()` | `win32ss/gdi/ntgdi/d3dkmt.c:25-32` | stub vacio (TODO CORE-20027) |
| DxgKrnl | `drivers/wddm/` | **no existe** |
| RDDM (`displib`) | `sdk/lib/drivers/rddm/` | **no existe** |
| Cabecera WDDM RTM | `sdk/include/ddk/d3dkmddi.h` | 241 lineas (recortada); la version real son 2083 |
| `dispmprt.h` | `sdk/include/ddk/` | **no existe** |
| Milcore / DWM | `win32ss/dwm/` | 1294 ficheros, **ya presente y ya compila** (`milcore.dll` se produce) |
| Wine DirectX | `dll/directx/wine/` | `d3d9`, `d3d10`, `d3d11`, `d3d12`, `wined3d`, `dxgi` presentes. `vkd3d` **si existe**, en `sdk/lib/vkd3d/` (27 fuentes), pero es una **libreria estatica** (`libvkd3d.a`) que se enlaza dentro de `d3d12.dll` y `wined3d.dll`: no hay ningun `vkd3d.dll` en la imagen |

### 3.2 Lo que hay en las 55 syscalls D3DKMT del kernel

Ninguna es una implementacion real:

- **48** devuelven `STATUS_PROCEDURE_NOT_FOUND` de forma explicita.
- **4** devuelven `return 1` (STATUS_UNKNOWN): `GetProcessSchedulingPriorityClass`,
  `SetProcessSchedulingPriorityClass`, `SharedPrimaryLockNotification`,
  `SharedPrimaryUnLockNotification`.
- **2** devuelven `return 0` (STATUS_SUCCESS) **sin rellenar la estructura de
  salida**: `OpenAdapterFromGdiDisplayName` y `OpenAdapterFromHdc`. Esto es
  peor que un fallo: el llamante cree que fue bien y recibe un handle basura.
  Es el bug mas grave de esta area.
- **1** es correcto: `CheckExclusiveOwnership` devuelve `FALSE` porque no hay
  DWM con ownership exclusivo.

### 3.3 Los tres prototipos del usuario y su estado real

| Prototipo | Ruta | Que aporta | Estado |
| --- | --- | --- | --- |
| `ReactOS-NT6.0` | `/home/demox/ReactOS-NT6.0` | `drivers/wddm/dxgkrnl/` (366+109 lineas), servicio DXGKrnl en `hivesys.inf` | **nunca compilado**: es el unico arbol que incluye `drivers/wddm` y **no tiene directorio de build**. No hay ningun log de build en todo `/home/demox` que mencione dxgkrnl |
| `reactos-Wddm-Win32k-Branch` | `/home/demox/reactos-Wddm-Win32k-Branch` | `sdk/lib/drivers/rddm/displib/` (196 lineas), `dispmprt.h` (1828), `d3dkmddi.h` (2083) | **compila** (build del 2026-09-07, tras 12 errores en milcore swlib la noche anterior) pero **sin `drivers/wddm`**: su ISO no contiene DxgKrnl |
| `build-Wddm-Win32k` | `/home/demox/build-Wddm-Win32k` | build dir de la rama Branch (`CMAKE_HOME_DIRECTORY` lo confirma) | ISO del 2026-09-07, 0 artefactos dxgkrnl |

Relacion con `reactos-gaming`: los tres tienen **historial git disjunto** del
repo actual (`reactos-gaming` son 89483 commits desde "Initial revision";
`ReactOS-NT6.0` tiene su propia rama `NT6.0-real`). Lo que hay que portar son
ficheros sueltos, no historia.

Lo que **ya esta dentro** de `reactos-gaming` y no hay que portar: los 1294
ficheros de `win32ss/dwm/` (milcore/DWM), `wined3d`, `d3dukmdt.h`,
`d3dkmthk.h`, `ntddvdeo.h` y `sdk/include/reactos/drivers/directx/dxg.h`
(identicos en los tres arboles).

### 3.4 El hallazgo que condiciona el plan: las dos mitades no encajan

El prototipo `dxgkrnl` y el prototipo `displib` implementan **modelos de
integracion opuestos**:

| | Modelo `displib` (RDDM de upstream ReactOS) | Modelo `dxgkrnl` (prototipo) |
| --- | --- | --- |
| Quien carga a quien | el **miniport** carga dxgkrnl (`ZwLoadDriver`, `displib/Dxgk.c:97`) | **win32k** lo cargaria via la export `DxgkInitialize` (ruta `DxStartupDxgkInt`) |
| Punto de enganche | device `\Device\DxgKrnl` + `IOCTL_VIDEO_DDI_FUNC_REGISTER`, que devuelve el puntero `DpiInitialize` | global `g_MiniportInitData` |
| Lo tiene el prototipo | - | **No**: su FDO se crea con nombre `NULL` (`dxgkrnl.c:254-260`) y `DxgkDispatchDeviceControl` solo reenvia o devuelve `STATUS_INVALID_DEVICE_REQUEST` (`dxgkrnl.c:44-56`) |

Adoptamos el **modelo `displib`**: es el de upstream ReactOS, el IOCTL ya esta
definido, y es el coherente con que el driver de display sea quien engancha el
adaptador. `IOCTL_VIDEO_DDI_FUNC_REGISTER` es
`CTL_CODE(FILE_DEVICE_VIDEO, 0xF, METHOD_NEITHER, FILE_ANY_ACCESS)`
(`sdk/include/reactos/rddm/rddm_private.h:11`).

La reconciliacion son tres piezas, ninguna dificil:

1. Crear el device `\Device\DxgKrnl` en dxgkrnl, ademas del FDO del adaptador.
2. `DxgkDispatchDeviceControl` atiende `IOCTL_VIDEO_DDI_FUNC_REGISTER` y
   escribe en el buffer la direccion de `DpiInitialize`.
3. `DpiInitialize` es **el cuerpo que ya existe** en `DxgkInitialize`
   (`dxgkrnl.c:189-241`): ya valida la version del miniport y ya rellena
   `g_MiniportInitData`. Solo hay que exponerlo por puntero.

Bug a corregir de paso: `displib/Dxgk.c:82-84` usa **operador coma**
(`if (!DriverObject, !RegistryPath)`), asi que en realidad solo comprueba
`RegistryPath`.

---

## 4. Fases

Cada fase es un PR. El orden importa: cada una deja al arbol en un estado
verificable.

### Fase 4.1 — PR1 · Portar el esqueleto · HITO: compila y carga

**Objetivo**: que `dxgkrnl.sys` exista, compile y se pueda cargar. Es el hito
que convierte la afirmacion "dxgkrnl operativo display-only (no esqueleto)" del
commit `bbdd0ae3a22` en un hecho verificado.

Ficheros a portar:

| Fichero en `reactos-gaming` | Origen | Lineas | Accion |
| --- | --- | --- | --- |
| `drivers/wddm/CMakeLists.txt` | `ReactOS-NT6.0` | 1 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.c` | `ReactOS-NT6.0` | 366 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.h` | `ReactOS-NT6.0` | 30 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.spec` | `ReactOS-NT6.0` | 44 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.rc` | `ReactOS-NT6.0` | 5 | nuevo |
| `drivers/wddm/dxgkrnl/CMakeLists.txt` | `ReactOS-NT6.0` | 30 | nuevo |
| `sdk/include/ddk/d3dkmddi.h` | Branch | 241 -> 2083 | **reemplazar, sin condiciones** (ver abajo) |
| `sdk/include/ddk/dispmprt.h` | Branch | 1828 | nuevo |
| `sdk/include/reactos/rddm/rddm_private.h` | Branch | 13 | nuevo |
| `sdk/lib/drivers/rddm/CMakeLists.txt` | Branch | 9 | nuevo |
| `sdk/lib/drivers/rddm/displib/CMakeLists.txt` | Branch | 10 | nuevo |
| `sdk/lib/drivers/rddm/displib/Dxgk.c` | Branch | 166 | nuevo, con la convencion de llamada corregida (ver abajo) |
| `drivers/CMakeLists.txt` | - | - | `+add_subdirectory(wddm)` |
| `sdk/lib/CMakeLists.txt` | - | - | `+add_subdirectory(drivers/rddm)` |
| `boot/bootdata/hivesys.inf` | `ReactOS-NT6.0:2241-2249` | 9 | servicio DXGKrnl, Start=3, grupo "Video Init" |
| `boot/bootdata/hivesys-dxgkrnl.inf` | - | 15 | **nuevo**: el servicio en un `.inf` aparte, solo en 0x600 |
| `modules/rostests/apitests/dxgkrnl/` | - | 3 | **nuevo**: test propio del PR, solo en 0x600 |

Riesgos que hay que atacar **en el primer build**, no "sobre la marcha":

- `d3dkmddi.h` de 241 a 2083 lineas: solo 4 ficheros lo incluyen
  (`win32ss/gdi/gdi32_vista/d3dkmt.c`, `win32ss/pch.h`,
  `drivers/wdm/audio/hdaudbus/driver.h`, `sdk/include/reactos/rddm/rxgkinterface.h`),
  pero `win32ss/pch.h` es el precompilado de todo win32k. La version larga
  redefine `DXGK_ALLOCATIONINFO` y afines, que **ya existen** en
  `sdk/include/psdk/d3dukmdt.h`: redefiniciones previsibles.
- `dispmprt.h` convive con el modelo de display actual (`videoprt.h`): revisar
  colision de simbolos.
- El prototipo **nunca se compiló**: el primer build puede sacar errores que su
  autor nunca vio. Tratar el PR1 como exploratorio, no como port mecanico.

**Lo que resulto al ejecutar el build** (todo verificado, no supuesto):

- **El riesgo de las redefiniciones era infundado**: los 241 lineas del
  `d3dkmddi.h` de `reactos-gaming` son un **subconjunto estricto** de los 2083
  de la rama Branch (un bloque de 297 lineas al principio y otro de 1545 al
  final). 0 redefiniciones, 0 simbolos en comun con `d3dukmdt.h`, `video.h`,
  `d3dkmthk.h` ni `rxgkinterface.h`. Por eso el header se sustituye **de forma
  incondicional**: el motivo de que el *driver* sea 0x600-only es el conjunto de
  exports, no el radio de impacto de la cabecera.
- `sdk/include/ddk/video.h` **si existe** (lo usa `dispmprt.h`), y
  `sdk/include/ddk/videoprt.h` **no**: el `videoprt.h` de ReactOS es privado
  (`win32ss/drivers/videoprt/videoprt.h`). Sin colision.
- `sdk/include/reactos/rddm/rxgkinterface.h` **ya existia** en `reactos-gaming`
  (upstream ReactOS) e incluye `<d3dkmddi.h>`. Usa `NTSTATUS` **sin `NTAPI`**
  en todos los callbacks de DxgKrnl: la convencion del arbol es **cdecl**.
- **`displib` nunca se compilo**, ni en la rama de origen: su directorio de
  objetos en `build-Wddm-Win32k` esta vacio. Es codigo sin compilar nunca.
- **Conflicto de convencion de llamada**: `dispmprt.h:1801-1806` declara
  `DxgkInitialize` **sin `NTAPI`** (cdecl) y `displib/Dxgk.c` la definia **con
  `NTAPI`** (stdcall): tipos incompatibles. Al enlazar, ademas, el `.spec`
  exportaba `DxgkInitialize@12` y el simbolo real era `DxgkInitialize` sin
  sufijo (`cannot export DxgkInitialize@12: symbol not defined`). El `.spec`
  declara `@ cdecl` y **se queda asi**; lo que hay que corregir es el `NTAPI`
  de las dos definiciones de `displib/Dxgk.c` y el del puntero local
  `DpiInitialize`.
- **`DPRINT` no imprime nada** con `#define NDEBUG`: `sdk/include/reactos/debug.h`
  compila `DPRINT` a nada y deja `DPRINT1` vivo. Todo el trazo del driver se
  ha pasado a `DPRINT1`, que si llega al log de serie.
- El `.spec` exporta 27 simbolos con `-version=0x600+`: 1 real
  (`DxgkInitialize`) y 26 stubs `@ stub`. Los stubs son exports con la firma
  correcta que devuelven `__wine_spec_unimplemented_stub`: **no son
  implementaciones**.
- **En el invitado el driver carga de verdad**: el servicio `DXGKrnl` llega a
  `SERVICE_RUNNING` y el log de serie muestra
  `(drivers/wddm/dxgkrnl/dxgkrnl.c:355) DxgKrnl: DriverEntry (operativo display-only, Start=3 manual, invoca miniport si hay)`.
  Para que eso ocurriera hizo falta resolver **dos trampas de instalacion**:
  - El `.sys` con `add_cd_file(... NO_CAB ...)` queda **suelto en el CD y no se
    instala**: el servicio fallaba con `ERROR_FILE_NOT_FOUND` (2) al arrancarlo.
    Sin `NO_CAB` va en el cabinet `reactos.cab` (directorio `3` =
    `system32\drivers`) y el instalador lo copia a `%WINDIR%\system32\drivers`.
  - Un apitest de ReactOS se registra con la macro **`START_TEST(nombre)`**
    (secciones `.test$A`/`.test$B<nombre>` del linker, ordenadas por
    `modules/rostests/test-section.lds`), no con un array manual: un test
    escrito a mano **compila, enlaza y no se encuentra nunca**
    (`Fatal: test 'X' does not exist.`).
  - Y un tercer detalle: un `.cmd` auxiliar con la suite **tampoco** se
    instala, asi que la suite se lanza desde `nt6regtest.cmd` (que si esta en
    el cab) **guardada por la existencia del ejecutable**.

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en `build-nt6-600` **y** en `build-nt6-502`.
2. El ISO 0x600 contiene `system32/drivers/dxgkrnl.sys`; el ISO 0x502 **no**.
3. Arranque: el serial log muestra `DxgKrnl: DriverEntry`, **sin bugcheck**, y
   el servicio `DXGKrnl` queda en `RUNNING` (verificado con la API del SCM,
   `StartServiceW` + `QueryServiceStatusEx`, desde
   `modules/rostests/apitests/dxgkrnl/`).
   - **Correccion respecto al plan original**: la linea `DxgkInitialize
     Version=...` **no puede aparecer en la 4.1**. `DxgkInitialize` solo la
     llama un miniport, a traves del IOCTL `IOCTL_VIDEO_DDI_FUNC_REGISTER`, y
     el miniport no existe hasta la 4.3. `DriverEntry` no la llama. Esa traza
     pasa a ser criterio de la **4.3**.
4. `smoke.py --profile session` devuelve `passed: true`.
5. Regresion 0x600-nt6: **70 suites** (69 + la nueva `StartDxgKrnl`),
   **>= 7964 tests**, **<= 28 fallos**, `missing=[]`, `crashed=[]`. La suite
   nueva solo se lanza en los builds con el driver, de modo que la linea base de
   0x502 sigue siendo **69 suites**. Los 28 fallos son los 27 de antes mas el
   de `ServiceNetwork`, que es inestable (el socket del servicio se publica
   tarde: `Our socket wasn't found!`, 7 tests menos y 1 fallo mas). La aritmetica
   cuadra: 7966 − 7 + 5 = 7964 y 27 + 1 = 28. **Verificado** el 2026-10-25.
   - **Aviso (2026-10-25)**: la primera vez que se lanzo la corrida completa con
     el driver dentro del cabinet, el SCM de ReactOS se caia: una carrera al
     liberar la imagen de un servicio compartido (`SERVICE_IMAGE.dwImageRunCount`
     se decrementaba dos veces: al parar el servicio y otra vez al borrar su
     registro) dejaba punteros colgantes y el heap de RTL lo detectaba
     (`heap.c:440,448,507`), con un AV posterior en el work item del SCM
     (`workitem.c:230`) que colgaba la corrida. **Es un bug pre-existente del
     SCM de ReactOS, no del driver**, y **ya esta corregido** en un commit
     propio (`[NT6] Corrige el use-after-free de la imagen de servicio en el
     SCM`): diagnostico, mecanismo y arreglo en `HANDOFF-AI.md` seccion 4.5.
     La linea base de 0x502 (69 suites) y el smoke de 0x600 no se ven afectados.
     **Verificado despues del arreglo**: dos regresiones completas 0x600
     consecutivas y limpias (70 suites, 7964 tests, 28 y 27 fallos,
     `missing=[]`, `crashed=[]`), sin assert del heap y sin deadlock del
     `ControlServiceCriticalSection`. El numero de fallos baila entre 27 y 28
     por la inestabilidad conocida de `ServiceNetwork`. Con el mismo binario:
     regresion 0x502 **69 suites, 7780 tests, 27 fallos**, `missing=[]`,
     `crashed=[]`, y smoke de 0x600 `passed: true`.

### Fase 4.2 — PR2 · dxgkrnl sirve el contrato de displib

Las tres piezas de la seccion 3.4, mas la correccion del operador coma en
`displib/Dxgk.c:82-84`.

**Criterios**: un test que haga el handshake completo (cargar, abrir
`\Device\DxgKrnl`, IOCTL) y verifique que devuelve un puntero ejecutable y que
llamarlo registra el miniport en `g_MiniportInitData`.

**Lo que resulto al ejecutarlo** (verificado, no supuesto):

- **El device de control se crea en `DriverEntry`**, no en `AddDevice`: el
  miniport lo necesita **antes** de que exista ningun adaptador (`\Device\
  DxgKrnl` + el enlace simbolico `\DosDevices\DxgKrnl` para el acceso de
  usuario). El FDO del adaptador sigue siendo lo que crea `DxgkAddDevice`,
  con nombre `NULL` como estaba. El unload borra el enlace y el device.
- **`DpiInitialize` es el cuerpo que ya existia** en `DxgkInitialize`
  (`dxgkrnl.c:236-287`): se extrajo tal cual a una funcion estatica y
  `DxgkInitialize` (el export) la llama. El puntero que devuelve el IOCTL es
  la direccion de `DpiInitialize`, con la **convencion cdecl** que declara
  `displib` (`NTSTATUS (*DpiInitialize)(PDRIVER_OBJECT, PUNICODE_STRING,
  PDRIVER_INITIALIZATION_DATA)`), no `NTAPI`.
- **El IOCTL es `METHOD_NEITHER`**, asi que el buffer es un puntero crudo: el
  driver lo escribe tal cual si el solicitante es de kernel (el miniport lo
  es) y lo sondea con `ProbeForWrite` si el solicitante es de usuario. El
  dispatch se registra **tambien** en `IRP_MJ_INTERNAL_DEVICE_CONTROL`, que es
  lo que construye `displib` (`IoBuildDeviceIoControlRequest(..., TRUE, ...)`
  es una llamada interna, no de usuario).
- **La version del miniport se valida con una sola comparacion**: el codigo
  anterior era `Version < DXGKDDI_INTERFACE_VERSION_VISTA && Version < 0x1052`,
  que es la misma prueba dos veces (`DXGKDDI_INTERFACE_VERSION_VISTA` es
  `0x1052`). Ahora es `Version < DXGKDDI_INTERFACE_VERSION_VISTA`.
- **El operador coma de `displib/Dxgk.c`** (`if (!DriverObject, !RegistryPath)`)
  era un bug: solo comprobaba `RegistryPath`. Ahora es `||`.
- **El test es un kmtest de kernel** (`modules/rostests/kmtests/dxgkrnl/`),
  porque el puntero que devuelve el IOCTL es una **direccion de kernel** que
  el modo de usuario no puede llamar. El driver de test hace el handshake
  entero: carga `DXGKrnl` con `ZwLoadDriver` (tolerando
  `STATUS_IMAGE_ALREADY_LOADED`), abre `\Device\DxgKrnl` con
  `IoGetDeviceObjectPointer`, pide el puntero por el IOCTL (por
  `IRP_MJ_DEVICE_CONTROL` y por `IRP_MJ_INTERNAL_DEVICE_CONTROL`) y lo llama.
- **Como se verifica que el miniport quedo registrado en
  `g_MiniportInitData`**: la copia es interna de `dxgkrnl.sys`, asi que no se
  puede leer desde fuera. La prueba es su **efecto observable**: tras la
  llamada, `dxgkrnl` invoca `DxgkDdiAddDevice` y `DxgkDdiStartDevice` del
  miniport, y el stub del test cuenta las llamadas. La 4.2 lo provocaba con
  un PDO de mentira y una llamada manual al `AddDevice`; desde la 4.3 lo
  hace el propio `dxgkrnl`, que crea un **adaptador sintetico** al
  registrarse un miniport (la costura con el PnP de display de ReactOS, que
  no existe).

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en las cuatro configuraciones.
2. Corrida dirigida: **2 suites, 24 tests, 0 fallos** (`StartDxgKrnl` 5 tests y
   `DxgKrnlHandshake` 19 tests, 0 fallos en las dos). El log de serie muestra
   el handshake entero: `device \Device\DxgKrnl creado`, dos veces
   `IOCTL_VIDEO_DDI_FUNC_REGISTER -> DpiInitialize=...`, el rechazo de la
   version `0x1000`, el rechazo del miniport sin `AddDevice`, el
   `DpiInitialize` con `Version=0x1052`, el `attach fallo` previsto y la
   llamada al `DxgkDdiAddDevice` del miniport (`ctx=D0D0D0D0`).
3. Regresion 0x600: **71 suites** (70 + la nueva), **>= 7983 tests**,
   **<= 28 fallos**, `missing=[]`, `crashed=[]`. La linea base de 0x502 sigue
   siendo **69 suites**: el test se lanza con la guarda
   `if exist "%WINDIR%\system32\drivers\dxgkrnl.sys"`, que en 0x502 no se
   cumple.
4. Smoke 0x600: `passed: true`.

**Lo que queda fuera de esta fase** (con honestidad): `displib` sigue sin
enlazarse con nadie. Su camino de `ZwLoadDriver` exige que `dxgkrnl` **no**
este cargado, asi que el test hace el handshake a mano en vez de llamar a
`displib::DxgkInitialize`; el miniport real de la 4.3 es quien hara ese
llamado. En la 4.2 tampoco hay adaptador de display, asi que el FDO de
`dxgkrnl` se queda sin lower y el `DxgkDdiStartDevice` del miniport no llega
a invoked (el stub solo cubre `AddDevice`).

### Fase 4.3 — PR3 · El miniport RDDM display-only

La pieza que falta en los tres arboles: **no existe ningun driver de display
que use RDDM**. `drivers/video` no existe en ningun arbol; los drivers de
display de ReactOS viven en `win32ss/drivers/displays/` (`vga`, `vga_new`) y
los miniports en `win32ss/drivers/miniport/`.

Ubicacion nueva: **`win32ss/drivers/displays/wddm_dod/`** (`wddm_dod.sys`),
modelado sobre `vga_new` mas `displib`.

- Entra por `DxgkInitializeDisplayOnlyDriver` (ruta KMDOD), que exige
  `DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WIN8`.
- Juego minimo de DDI: `DxgkDdiAddDevice`, `DxgkDdiStartDevice`,
  `DxgkDdiStopDevice`, `DxgkDdiRemoveDevice`, `DxgkDdiQueryAdapterInfo`,
  `DxgkDdiQueryDisplayConfig`, `DxgkDdiSetVidPnSourceOwner`,
  `DxgkDdiCommitVidPn`, `DxgkDdiWaitForVerticalBlankEvent`.
- Display-only: un VidPn source y un VidPn target, modo 1x1.
- Registro en el servicio `WddmDod` (Start=3, grupo "Video Init").

**Criterios**: `sc start` del miniport -> se registra con dxgkrnl via el IOCTL
-> dxgkrnl invoca `DxgkDdiAddDevice` y `DxgkDdiStartDevice` -> aparecen en el
serial log las trazas de **ambas** mitades.

**Costura a resolver explicitamente**: el PnP del driver de display de ReactOS
es el de `videoprt`, no el de DxgKrnl. Hay que decidir como se enlaza el
miniport con el PDO de display y como conviven los dos caminos de
presentacion.

**Lo que resulto al ejecutarlo** (verificado, no supuesto):

- **El miniport es un driver de kernel mas (`wddm_dod.sys`)**, no una
  biblioteca: se carga como servicio (`WddmDod`, Start=3, grupo "Video Init",
  en `boot/bootdata/hivesys-dxgkrnl.inf`, o sea **solo en 0x600** como
  `dxgkrnl`). Su `DriverEntry` llena un `KMDDOD_INITIALIZATION_DATA` y llama a
  `DxgkInitializeDisplayOnlyDriver`, que es `displib` hablando con `dxgkrnl`.
- **La ruta KMDOD necesita el contrato Win8 y el arbol esta en Vista**: el
  arbol define `DXGKDDI_INTERFACE_VERSION=0x1052` y la funcion KMDOD solo
  existe desde `0x300E`. La solucion es **local**, no global: los tres
  sitios que hablan del contrato WDDM (el miniport, `displib` y `dxgkrnl`)
  cambian la definicion a `0x300E` en su `CMakeLists.txt` con
  `remove_definitions` + `add_definitions`, como ya hacia la suite de gdi32.
  Es importante que los **tres** lo hagan: `DXGK_START_INFO` y
  `DXGKRNL_INTERFACE` cruzan la frontera del DDI y sus tamanos tienen que
  coincidir en los dos lados.
- **`displib` estaba roto de verdad y el miniport no podia registrar-se**:
  - `IoGetDeviceObjectPointer` recibe cuatro argumentos
    (`ObjectName`, `Access`, `PFILE_OBJECT *FileObject`,
    `PDEVICE_OBJECT *DeviceObject`) y el codigo pasaba
    `(PFILE_OBJECT *)&DriverInitializationData` en el hueco del
    `PFILE_OBJECT`: el driver escribia ahi un `PFILE_OBJECT` y **machacaba la
    tabla de DDI del miniport**.
  - El IOCTL se construia **asincrono** (`IoBuildDeviceIoControlRequest` con
    evento) y **no se esperaba**: `DpiInitialize` se llamaba con un puntero
    que todavia no estava escrito.
  - `ZwLoadDriver` fallaba con `STATUS_IMAGE_ALREADY_LOADED` cuando
    `dxgkrnl` ya estaba cargado (que es el caso normal: el servicio
    `DXGKrnl` ya esta instalado), y el camino de error **descargaba**
    `dxgkrnl` aunque no lo hubiera cargado esta llamada.
  - `RDDM_FindIoControlCode` devolvia `0` (con `UNIMPLEMENTED`) para la ruta
    `KmDod`.
- **`DpiInitialize` instaba los dispatches de `dxgkrnl` sobre el
  `DriverObject` del miniport**: en el modelo RDDM el `DriverObject` que
  llega por el puntero es **el del miniport**, no el de `dxgkrnl`. Ahora los
  dispatches, el `AddDevice` y el unload se instalan en el `DriverObject` de
  `dxgkrnl` (que es el suyo propio, no el que le pasa el miniport).
- **La costura con `videoprt`**: en ReactOS no hay ningun PDO de display al
  que `dxgkrnl` pueda anexarse (la pila de display es de `videoprt`, que
  crea su propio `\Device\VideoN`). Decision: **el propio `dxgkrnl` crea un
  adaptador sintetico** (`\Device\DxgKrnlAdapter`) cuando se registra un
  miniport, y le pasa por `AddDevice` y `StartDevice` su DDI. El adaptador
  sintetico se queda **sin device inferior** (el attach falla a proposito,
  igual que en la prueba de la 4.2) porque no hay hardware debajo. Si se
  registra otro miniport, el adaptador anterior se rehace: solo se llaman
  `StopDevice`/`RemoveDevice` del miniport anterior si los punteros DDI
  coinciden con los nuevos (si no coinciden, el miniport anterior puede
  haberse descargado ya y sus punteros estarian colgando).
- **El juego de DDI que de verdad existe en este arbol**: el plan pedia
  nueve DDI, pero `QueryDisplayConfig`, `SetVidPnSourceOwner` y
  `WaitForVerticalBlankEvent` **no estan declarados** en las cabeceras de
  este arbol (`d3dkmddi.h`/`dispmprt.h` son un port parcial), y sus
  estructuras (`DXGK_QUERYDISPLAYCONFIG`, `DXGK_VIDPNSOURCEOWNER`, ...)
  tampoco. Implementarlos habia que inventar el contrato WDDM entero, asi que
  el miniport implementa los que **si** existen: `AddDevice`, `StartDevice`,
  `StopDevice`, `RemoveDevice`, `QueryAdapterInfo`, `CommitVidPn` y
  `PresentDisplayOnly`. Los tres que faltan quedan para cuando win32k (la
  4.4) sea el que pida el VidPn de verdad.
- **La presentacion no existe todavia**: `PresentDisplayOnly` cuenta y
  descarta; `CommitVidPn` solo valida. El VidPn es de un source y un target
  en modo 1x1 a 32 bpp.
- **La regresion completa destapo un bug del heap de RTL (pre-existente de
  ReactOS, no del trabajo NT6)**: la primera corrida de la 4.3 se quedo
  **colgada** en la suite `ServiceArgs` con tres asserts
  `NextHintIndex != 0xFFFFFFFF` (`sdk/lib/rtl/heap.c:335`) y el invitado
  parado en el prompt del depurador (`finished=False`, 65 de 69 suites
  lanzadas). El sintoma es **intermitente** (2 de 5 corridas). La causa: el
  heap guarda las clases de tamano en **dos sitios que tienen que ir en
  sincronia** (el bitmap `FreeHintBitmap` y la lista global `FreeLists`) y se
  desincronizan; cuando eso pasa, la busqueda de la clase mayor devuelve
  `0xFFFFFFFF` (no hay **ningun** bit puesto), salta el assert y, al
  continuar, el codigo hace `InsertTailList(Heap->FreeHints[0xFFFFFFFF], ...)`:
  **escribe fuera del heap**. El arreglo: esa rama no vuelve a usar un indice
  de hint invalido, el hint de la lista dedicada solo puede apuntar a un bloque
  de esa lista y, si el bitmap y la lista estan desincronizados, el heap **se
  reconstruye solo** (`RtlpRebuildFreeList()`). La razon por la que se
  desincronizan **no se ha identificado** (con instrumentacion se ve una lista
  sin orden con todos los hints a NULL). Diagnostico completo:
  `HANDOFF-AI.md` seccion 4.6.
- **La regresion 0x502 destapo una carrera del SCM (pre-existente de ReactOS,
  tampoco del trabajo NT6)**: el contador de ejecucion de la imagen de un
  servicio se modificaba **bajo dos locks distintos** (la seccion critica del
  control en el camino de arranque, el lock de la base de datos en el de
  parada), de modo que la imagen se podia liberar mientras otro hilo la
  usaba (use-after-free en `dwImageRunCount`). Corregido con
  `ScmStopServiceImage()`: el contador se lee y se modifica **siempre bajo el
  `ControlServiceCriticalSection`**, y el paquete `SERVICE_CONTROL_STOP` se
  envia fuera de ese lock y fuera del lock de la base de datos. Con el
  arreglo, 0x502 vuelve a la linea base. Diagnostico completo:
  `HANDOFF-AI.md` seccion 4.7.
- **El SCM tenia ademas referencias COLGADAS a la imagen de servicio** (bug
  pre-existente de ReactOS, tampoco del trabajo NT6): los caminos que sueltan
  la referencia (parada y fallo de arranque) solo ponian `lpImage = NULL` cuando
  la cuenta llegaba a 0, con lo que un servicio parado dejaba un puntero sin
  contar y la imagen se podia liberar mientras ese servicio seguia apuntando a
  ella (uso despues de liberacion y doble liberacion). El arreglo anterior
  habia metido ademas un AV determinista: `ScmClearServiceImageReferences()`
  dejaba el `lpImage` del propio servicio en NULL y el camino de fallo pasaba
  luego ese NULL a `ScmRemoveServiceImage()`. Corregido con
  `ScmReleaseServiceImage()`: **unico** punto de suelta, que desacopla la
  imagen del servicio **antes** de decrementar la cuenta (suelta idempotente y
  sin punteros colgados). Con el arreglo, 0x600 da 28 fallos (27 estables + el
  condicional de `LockServiceDatabase`) y 0x502 vuelve **exactamente** a la
  linea base, ambas sin asserts del heap. Diagnostico completo:
  `HANDOFF-AI.md` seccion 4.13.

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en las cuatro configuraciones.
2. Corrida dirigida: **3 suites, 29 tests, 0 fallos** (`StartDxgKrnl` 5,
   `DxgKrnlHandshake` 19, `StartWddmDod` 5). El log de serie muestra las
   trazas de **las dos mitades**: `Displib: DxgkInitialize`, el
   `IOCTL_VIDEO_DDI_FUNC_REGISTER -> DpiInitialize=...`, el
   `DpiInitialize Version=0x300e`, el `DxgkDdiAddDevice` del miniport
   (`contexto ... creado`), su `DxgkDdiStartDevice` (`display-only 1x1 32
   bpp`) y el `registrado con dxgkrnl`.
3. Regresion 0x600: **72 suites** (71 + la nueva), **7988 tests**,
   **27 fallos**, `missing=[]`, `crashed=[]`, **sin asserts del heap**. La
   aritmetica: 7983 (linea base de la 4.2) + 5 (`StartWddmDod`) = 7988, con
   `ServiceNetwork` haciendo 32 checks en vez de 39 (su socket llega tarde:
   la suite se salta 7 tests y anade 1 fallo, como ya estaba documentado).
   Regresion 0x502: **69 suites, 7780 tests, 27 fallos**, `missing=[]`,
   `crashed=[]`, **sin asserts y sin deadlocks**. La linea base de 0x502 no
   cambia en numero de suites: el servicio `WddmDod` y el driver no existen
   en 0x502, y el `.cmd` lo lanza con la guarda
   `if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`.
4. Smoke 0x600: `passed: true`.

**Lo que queda fuera de esta fase**: el miniport **no dibuja nada** (no hay
framebuffer al que presentar, no hay DMA, no hay fences) y **no es el
responsable de la pantalla**: el camino de presentacion real sigue siendo el
de `videoprt` + el driver de display de ReactOS. El miniport solo demuestra
que el contrato RDDM de verdad funciona de punta a punta.

### Fase 4.4 — PR4 · win32k engancha a dxgkrnl (CORE-20027)

`DxStartupDxgkInt()` (`win32ss/gdi/ntgdi/d3dkmt.c:113`) deja de ser un stub
vacio: win32k abre `\Device\DxgKrnl`, hace el IOCTL, obtiene la interfaz y la
usa. El TODO original dice exactamente eso: "Let DxgKrnl know it's time to
start all adapters, and obtain the win32k<->dxgkrnl interface via an IOCTRL".

**Que se implemento** (tres piezas: el handshake, el marshalling y el
provider):

1. **Handshake win32k ↔ dxgkrnl** (`win32ss/gdi/ntgdi/d3dkmt.c:45`
   `DxgQueryInterface()`, `:113` `DxStartupDxgkInt()`, `:141`
   `DxgEnsureInterface()`): win32k abre `\Device\DxgKrnl` con
   `IoGetDeviceObjectPointer()`, construye el IRP del IOCTL
   `IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE`
   (`sdk/include/reactos/rddm/rddm_private.h`) con
   `IoBuildDeviceIoControlRequest()` y recibe la tabla de 50 callbacks
   (`REACTOS_WIN32K_DXGKRNL_INTERFACE`, en
   `sdk/include/reactos/rddm/rxgkinterface.h`). El handshake es **perezoso**:
   ocurre en la primera llamada que lo necesita, no al arrancar win32k, y su
   resultado queda cacheado.
   - El IRP se arma a mano en vez de con `EngDeviceIoControl()`: el IOCTL es
     `METHOD_NEITHER` con un buffer de kernel, no con la envoltura de Win32
     de GDI.
   - `Irp->RequestorMode` se fija a `KernelMode` a proposito: el buffer
     contiene direcciones de kernel (la tabla de callbacks), asi que el driver
     exige llamante de kernel (`drivers/wddm/dxgkrnl/dxgkrnl.c:128`).
   - Arreglo en ntoskrnl: `IoBuildDeviceIoControlRequest()` **no** fijaba
     `RequestorMode` (`ntoskrnl/io/iomgr/irp.c`), con lo que el driver
     recibia el modo obsoleto del lookaside y la comprobacion era
     indeterminada. Ahora fija `KernelMode`, igual que Windows.

2. **Marshalling user ↔ kernel**. El limite lo cruza win32k (es quien vive
   entre los dos mundos), no el driver:
   - helpers `DxgCopyFromUser()` (`:157`), `DxgCopyToUser()` (`:183`),
     `DxgProbeUserWritable()` (`:214`) y `DxgCopyStringFromUser()` (`:242`),
     todos con `_SEH2_TRY`/`_SEH2_EXCEPT`, `ProbeForRead()`/`ProbeForWrite()`
     con alineacion 1 y `RtlCopyMemory()`.
   - macros `DXG_FORWARD_IN` (`:284`) y `DXG_FORWARD_INOUT` (`:303`): el
     proveedor **siempre** recibe una copia del request en memoria de kernel.
     Que sea `IN` o `INOUT` lo decide la const-correctness del typedef del
     provider, no el criterio del autor.
   - 44 syscalls genericas quedan despachadas por las macros. Las que
     necesitan rebote explicito lo tienen:
     - `NtGdiDdDDIOpenAdapterFromDeviceName` (`:498`): `pDeviceName` se copia a
       un buffer de kernel de 64 WCHAR (`DXG_MAX_DEVICE_NAME_CHARS`) y el
       puntero original se **restaura** antes del copy-out (si no, el copy-out
       escribiria encima del puntero del user).
     - `NtGdiDdDDIQueryAdapterInfo` (`:749`): `pPrivateDriverData` se rebota
       con `ExAllocatePoolWithTag('dXqB')`, con tope de 64 KB
       (`DXG_MAX_PRIVATE_DRIVER_DATA`), y se devuelve al user tras la llamada.
     - `NtGdiDdDDIGet/SetProcessSchedulingPriorityClass`: el proceso se
       resuelve en kernel y la clase de prioridad se mapea en los dos
       sentidos (Win32 ↔ `D3DKMT_SCHEDULINGPRIORITYCLASS`); el dato de user
       se copia con `DxgCopyToUser()`.

3. **Provider en dxgkrnl** (`drivers/wddm/dxgkrnl/wddminterface.c`, nuevo):
   - `DxgIntOpenAdapter*` (`:59`, `:94`, `:111`) devuelven un **token opaco**
     (`DXGKRNL_ADAPTER_HANDLE_TAG 0x0d3a0000` | indice, `:33`) y no un HANDLE
     de NT: un HANDLE real se trunca en x64 y un `ZwClose()` sobre un token
     malicioso podria cerrar cualquier objeto. La tabla tiene 16 entradas,
     se toma con `InterlockedCompareExchange()` y se libera con
     `InterlockedExchange()`, y guarda el PID del dueno
     (`PsGetCurrentProcessId()`).
   - `DxgIntCloseAdapter()` (`:138`) valida el token **y** el PID: token
     desconocido ⇒ `STATUS_PROCEDURE_NOT_FOUND`; token de otro proceso ⇒
     `STATUS_INVALID_HANDLE`.
   - LUID sintetico `{0x524f5300, 0x00000001}` (mismo esquema 'ROS' que
     `D3DKMTEmuMakeLuid()`, `win32ss/gdi/gdi32_vista/d3dkmt.c:127`) y
     `VidPnSourceId = 0`.
   - Lo que dxgkrnl todavia no implementa devuelve `STATUS_PROCEDURE_NOT_FOUND`:
     es exactamente el status que la emulacion de user mode de `gdi32_vista`
     ya usa para distinguir "el driver no lo hizo" de "el driver fallo", y por
     eso la tabla de callbacks puede crecer sin romper el camino de reserva.

**Decisiones que se tomaron (y por que)**:

- **El marshalling lo hace win32k**, no el driver: quien cruza el limite
  user/kernel es win32k, y asi el provider no tiene que decidir en cada
  callback si un puntero es de kernel o de user.
- **Token opaco en lugar de HANDLE de NT**: el handle que ve la aplicacion
  tiene que ser opaco; con un HANDLE de kernel el usuario puede hacer
  `CloseHandle()` sobre el descriptor de otro proceso o sobre uno recycled.
- **`STATUS_PROCEDURE_NOT_FOUND` significa "no implementado"**: preserva el
  status que el usuario ve hoy y mantiene el camino de reserva de la
  emulacion, que llama al kernel primero para `CloseAdapter`, `CreateDevice`,
  `DestroyDevice` y `SetVidPnSourceOwner`.
- **No se toco `gdi32.spec`**: los alias experimentales que se llegaron a
  poner (`D3DKMTCloseAdapter` y `D3DKMTOpenAdapterFromGdiDisplayName` con
  destino en `gdi32_vista`) se revirtieron. Decidir por API "dxgkrnl o
  emulacion" es trabajo de la **4.5**, y wined3d llama a
  `D3DKMTOpenAdapterFromGdiDisplayName`, asi que en 4.4 no se toca el
  routing de user mode.

**Seguridad**:

- El driver exige `RequestorMode == KernelMode` **y** buffer por encima de
  `MmHighestUserAddress` (`drivers/wddm/dxgkrnl/dxgkrnl.c:90` y `:128`). Sin
  la segunda comprobacion, un proceso de user mode podria pedir la tabla de
  callbacks y escribir en cualquier direccion de kernel.
- Se elimino el `ProbeForWrite(Buffer, Length, sizeof(ULONG))` del IOCTL de
  registro: `Length` lo controlaba el usuario y una longitud invalida
  producia una excepcion no controlada (BSOD).

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en las cuatro configuraciones (0x502, 0x600,
   0x600 con `NT6_PRODUCT_VERSION`, y la variante de regtest).
2. Corrida dirigida: la suite nueva `D3dkmtOpenAdapter`
   (`modules/rostests/apitests/dxgkrnl/D3dkmtOpenAdapter.c`) da **14 checks,
   0 fallos**. El log de serie muestra las tres mitades: el IOCTL
   `IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE -> tabla win32k entregada`, el
   `DxStartupDxgkInt: la interfaz de dxgkrnl esta lista` y la apertura del
   adaptador con LUID no nula.
3. Regresion 0x600: **73 suites** (72 + la nueva), **8002 tests**,
   **27 fallos**, `missing=[]`, `crashed=[]`, **sin asserts del heap**. La
   aritmetica: 7988 (linea base de la 4.3) + 14 (la suite nueva) = 8002, y
   el numero de fallos no cambia.
4. Regresion 0x502: **69 suites, 7780 tests, 27 fallos**, `missing=[]`,
   `crashed=[]`. La linea base de 0x502 no cambia: el driver y el servicio
   `WddmDod` no existen en 0x502 y el `.cmd` lanza la suite con la guarda
   `if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`. En una de las tres
   corridas de 0x502 de esta fase salio **28** fallos: el extra era
   `LockServiceDatabase: *lpLockStatus->lpLockOwner = "\0"`, el condicional ya
   documentado (no tiene nada que ver con D3DKMT) y que no salio en las otras
   dos corridas ni en las dos de 0x600.
5. Smoke 0x600: `passed: true`. Smoke 0x502: `passed: true`.

**Lo que queda fuera de esta fase**: el provider es un **esqueleto**: el
adaptador existe, tiene LUID, se abre y se cierra, pero no hay presentacion,
ni fences, ni comandos de GPU. Los punteros anidados de los requests (rectangulos,
superficies, datos privados del driver) siguen apuntando a memoria del
proceso que llama: el provider no debe tocarlos salvo que win32k los rebote,
y hoy solo se rebotan el nombre de dispositivo y los datos privados de
`QueryAdapterInfo`. El contrato queda escrito en el propio
`rxgkinterface.h`.

### Fase 4.5 — PR5 · E4.1 + E4.2: contrato honesto y emulacion completa

Esta fase es la que hace que **los juegos funcionen**, y no necesita dxgkrnl.

#### Que habia (medido, no supuesto)

`gdi32.dll` exporta **60** funciones `D3DKMT*`, todas con la puerta
`-version=0x600+` (`win32ss/gdi/gdi32/gdi32.spec:616-675`). De esas 60:

- **50** eran *forwarders* a las syscalls `NtGdiDdDDI*` del kernel: el
  usuario no podia cambiar el status que recibia, y 45 de ellas no tenian
  ninguna respuesta util (el provider de dxgkrnl respondia
  `STATUS_PROCEDURE_NOT_FOUND` y el usuario se lo comia tal cual).
- **10** eran simbolos locales implementados en
  `win32ss/gdi/gdi32_vista/d3dkmt.c` (la "emulacion"): `CheckVidPnExclusiveOwnership`,
  `CloseAdapter`, `CreateDCFromMemory`, `DestroyDCFromMemory`, `CreateDevice`,
  `DestroyDevice`, `OpenAdapterFromGdiDisplayName`, `OpenAdapterFromLuid`,
  `QueryVideoMemoryInfo` y `SetVidPnSourceOwner`.

El plan de la 4.3 decia "las 52 exports user-mode sin emulacion": el numero
real era **50**, y solo **3** de ellas no tienen syscall en el kernel
(`OpenAdapterFromLuid`, `QueryVideoMemoryInfo` y `CheckVidPnExclusiveOwnership`:
son user-mode por definicion). El resto son syscalls de win32k.

#### Decisiones (y por que)

1. **El reparto vive en el fuente compartido de `gdi32_vista`**, no en
   `gdi32.dll`. wined3d importa **por nombre** las 9 exports de
   `gdi32_vista.dll` (verificado con `objdump -p` sobre `d3dwine.dll`), y
   `gdi32.dll` enlaza `gdi32_vista_static`. Por eso el codigo nuevo esta en
   `win32ss/gdi/gdi32_vista/d3dkmtapi.c`, que se compila en las dos DLL: los
   dos caminos (gdi32 de 0x600 y gdi32_vista de cualquier linea) dan la misma
   respuesta.
2. **El kernel responde primero; la emulacion es el camino de reserva**. Cada
   export llama a la syscall y, solo si el kernel contesta
   `STATUS_PROCEDURE_NOT_FOUND` o `STATUS_DEVICE_NOT_CONNECTED` (la senal
   unificada de "no hay provider"), toma el camino de user mode. Con dxgkrnl
   presente gana el provider; sin el (o sin miniport) gana la emulacion; y el
   usuario ve la misma respuesta en los dos casos.
3. **El subconjunto display-only se emula, el subconjunto de GPU no**:
   - display-only (se emula): `OpenAdapterFromGdiDisplayName`,
     `OpenAdapterFromDeviceName`, `OpenAdapterFromHdc`, `OpenAdapterFromLuid`,
     `CloseAdapter`, `CreateDevice`, `DestroyDevice`, `SetVidPnSourceOwner`.
   - estado real de GPU: las otras 47 ⇒ **`STATUS_NOT_SUPPORTED`**, que dice
     "este sistema no puede hacer eso", en vez de
     `STATUS_PROCEDURE_NOT_FOUND`, que dice "nadie lo implemento" y no
     distingue de un fallo.
   - `QueryVideoMemoryInfo` y `CheckVidPnExclusiveOwnership` no tienen
     syscall: las responde la emulacion con `STATUS_NOT_SUPPORTED` (no hay
     memoria de video que contar ni compositor que tenga la pantalla).
4. **Los handles de la emulacion tienen su propia etiqueta** (`0x0ada0000` para
   los adaptadores, `0x0de00000` para los dispositivos), distinta de la del
   provider (`0x0d3a0000`/`0x0d3e0000`), para que un token de uno no se
   confunda con un token del otro.
5. **El provider de dxgkrnl amplia el subconjunto de dispositivos**:
   `CreateDevice`, `DestroyDevice` y `SetVidPnSourceOwner` se implementaron
   tambien en el provider (`drivers/wddm/dxgkrnl/wddminterface.c`), con su
   propia tabla de dispositivos, para que en 0x600 el camino display-only
   entero pase por dxgkrnl y la emulacion solo atienda a lo que no hay
   provider.
6. **5 forwarders se quedan**: `CheckExclusiveOwnership`,
   `GetProcessSchedulingPriorityClass` y `SetProcessSchedulingPriorityClass`
   (tienen implementacion real en el kernel y no dependen de la GPU) mas
   `CreateDCFromMemory` y `DestroyDCFromMemory` (que ya tienen
   implementacion real en `win32ss/reactx/ntddraw/d3dkmt.c`).

#### El test

La planificacion apuntaba a `modules/rostests/apitests/win32u/win32u_vista/`,
pero **ese directorio no es una suite de tests**: es el stub DLL del API-set
(`main.c`, `sys-stubs.S`, `w32ksvc32.h`, `w32ksvc64.h`, `win32u_vista.spec`). La
suite real de win32u es `modules/rostests/apitests/win32u/`, y sus tests
(`ntgdi/*.c`) **no pueden llegar a las syscalls D3DKMT** (son de win32k y de
gdi32, no de user32).

El test de esta fase es propio y va en la suite de gdi32:
`modules/rostests/apitests/gdi32/D3dkmtContract.c`. Resuelve las exports **por
nombre** con `GetProcAddress`, de gdi32.dll y, si no estan ahi, de
`gdi32_vista.dll`, para que el mismo test corra en las dos lineas (en 0x502
gdi32.dll no exporta ninguna `D3DKMT*`). Comprueba:

- ninguna export desreferencia un request que no esta (todas con `NULL` ⇒
  `STATUS_INVALID_PARAMETER`);
- el camino de ida y vuelta del subconjunto display-only: abrir por LUID,
  crear un dispositivo, soltar la propiedad de la fuente, destruir el
  dispositivo y cerrar el adaptador, con handles no nulos y con el adaptador
  ya cerrado rechazando un segundo `CloseAdapter`;
- la liberacion de la propiedad de una fuente funciona y su toma responde
  `STATUS_NOT_SUPPORTED` (mismo resultado en las dos lineas);
- las llamadas de GPU (`Present`, `QueryStatistics`) responden
  `STATUS_NOT_SUPPORTED` y no un exito falso.

El `.cmd` del arnes lanza la suite nueva al final
(`boot/bootdata/livecd/nt6regtest.cmd`), con lo que la linea base sube a **74
suites** en 0x600 y **70** en 0x502.

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en las cuatro configuraciones (0x502, 0x600,
   0x600 con `NT6_PRODUCT_VERSION`, y la variante de regtest).
2. Corrida dirigida: la suite nueva `D3dkmtContract`
   (`modules/rostests/apitests/gdi32/D3dkmtContract.c`) da **28 checks,
   0 fallos** en 0x600 (y 16 checks, 0 fallos, 1 saltado en 0x502, donde
   `gdi32.dll` no exporta ninguna `D3DKMT*`).
3. Regresion 0x600: **74 suites** (73 + la nueva), **8030 tests**,
   **27 fallos**, `missing=[]`, `crashed=[]`, **sin asserts del heap**. La
   aritmetica: 8002 (linea base de la 4.4) + 28 (la suite nueva) = 8030, y
   el numero de fallos no cambia.
4. Regresion 0x502: **70 suites, 7796 tests, 27 fallos**, `missing=[]`,
   `crashed=[]`. La linea base de 0x502 sube en **una suite** (la nueva, que
   vive en `gdi32_apitest.exe`, que existe en las dos lineas) y en **16
   checks**. Las tres suites de `dxgkrnl` siguen sin existir en 0x502 (el
   driver y el servicio `WddmDod` no existen y el `.cmd` las guarda con
   `if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`).
5. Smoke 0x600: `passed: true`. Smoke 0x502: `passed: true`.

**Lo que queda fuera de esta fase**: las 47 APIs que necesitan estado real de
GPU no se emulan (ni se deben emular: inventarse una GPU es peor que decir
que no hay). `D3DKMTEnumAdapters` y `D3DKMTEnumAdapters2` **no** se anaden:
no estan en `gdi32.spec` y el winetest de Wine que las usa espera 32 o 34
adaptadores, que pasaria de "skip" a "fail". DXGI y D3D siguen siendo los
ports de Wine (`dll/directx/wine/dxgi`, `dll/directx/wine/wined3d`): esta fase
les da un camino de user mode que no se rompe, no un stack de DirectX.

### Fase 4.6 · Documentacion del camino a WDDM completo

**Estado: cerrada** (fase de documentacion, sin codigo).

`WDDM-ROADMAP.md` es el plan de largo plazo: el punto de partida **verificado**
(que existe y que no, con referencias `fichero:linea`), las decisiones
tomadas y su motivo, la segmentacion R0 a R7 con su salida verificable, la
piramide de verificacion (arnes en QEMU, framebuffer de ReactOS, Vulkan por
software con lavapipe, GPU fisica) y la **Fase 5.1 = R0** como siguiente paso
ejecutable, con tareas, criterios de aceptacion, puertas y riesgos.

**Criterios de aceptacion (hito)**:

1. El punto de partida esta **verificado**, no supuesto: las 50 entradas de la
   tabla de callbacks del provider (`drivers/wddm/dxgkrnl/wddminterface.c:486-537`)
   con **9 implementadas y 41 stub** (`:424-464`); los **7** `DxgkDdi*` del
   miniport (`win32ss/drivers/displays/wddm_dod/wddm_dod.c`); que **nada en
   win32k** llama a las syscalls `D3DKMT*` (las unicas llamadas estan en
   `win32ss/gdi/gdi32_vista/d3dkmtapi.c`, en user mode) y que
   `DxgkDdiPresentDisplayOnly` **no lo invoca nadie**; que el `vkd3d` del
   arbol es 1.x y **estatico** (enlazado dentro de `d3d12.dll` y
   `wined3d.dll`, sin ningun `vkd3d.dll` ni ICD de Vulkan); y que esta
   maquina **no tiene GPU PCI** (el arnes arranca en QEMU con el stdvga).
2. Las decisiones que el roadmap pedia estan **tomadas y anotadas con su
   motivo**: D3D12 por `vkd3d-proton` mas un ICD de Vulkan sobre WDDM (D-1);
   R7 se verifica primero con **lavapipe** (el host ya tiene `lvp_icd.json`)
   y la GPU fisica (GT 710 con adaptador serie) queda como segunda via (D-2);
   `win32u.dll` se documenta y no se cablea (D-4); el siguiente paso
   ejecutable es R0 (D-5).
3. La segmentacion R0-R7 tiene **una salida verificable por segmento** y las
   dependencias entre segmentos estan escritas.
4. El siguiente paso ejecutable (Fase 5.1 = R0) tiene tareas, criterios de
   aceptacion, puertas y riesgos.
5. `docs/nt6/MATRIZ-SOPORTE.md` registra las desviaciones que salieron de las
   decisiones: **D16** (no hay GPU fisica en la maquina de desarrollo, asi que
   R7 se verifica con software) y **D17** (`win32u.dll` no funcional).

**Lo que esta fase NO hace**: no escribe codigo. La primera linea de codigo
de la Etapa 5 es la Fase 5.1 (R0).

### Fase 5.1 — R0 · El path display-only con VidPn real

**Estado: cerrada** (fase de codigo, con apitest propio).

El plan largo esta en `WDDM-ROADMAP.md` seccion 7 (que ademas cuenta lo que
se cambio del plan original con el codigo delante). En resumen:

- **El SDK**: los tipos del contrato del VidPn display-only
  (`DXGK_VIDPN_SOURCE/TARGET/PATH/CONFIG`, `DXGKARG_QUERYDISPLAYCONFIG`,
  `DXGKDDI_QUERYDISPLAYCONFIG`) en `sdk/include/ddk/d3dkmddi.h`, y la
  extension de ReactOS con `DxgkDdiPresentDisplayOnly` y
  `DxgkDdiQueryDisplayConfig` al final de `DRIVER_INITIALIZATION_DATA`
  (`sdk/include/ddk/dispmprt.h`), guardada por version de la interfaz para no
  romper la compilacion de 5.2.
- **Los fallos de fondo** (sin ellos, nada de lo demas llega al miniport):
  1. `displib` hacia un cast entre `KMDDOD_INITIALIZATION_DATA` y
     `DRIVER_INITIALIZATION_DATA`, que tienen layouts distintos, asi que
     `DxgkDdiCommitVidPn` y `DxgkDdiPresentDisplayOnly` se leian en offsets
     equivocados. Ahora `DxgkInitializeDisplayOnlyDriver` mapea campo a campo
     (`sdk/lib/drivers/rddm/displib/Dxgk.c`).
  2. El marshalling de win32k no copiaba de vuelta el resultado de los
     syscalls que lo devuelven en el struct (`D3DKMTCreateDevice` entre
     otros): con `DXG_FORWARD_IN` el device salia vacio y todo lo de despues
     fallaba con `STATUS_INVALID_HANDLE`. Los que son `_In_ const` en su
     prototipo se quedan con `IN` (`ProbeForWrite` **escribe** en la pagina
     en ReactOS).
  3. (Falso positivo descartado: el layout de `D3DKMT_*` en el kernel y en
     user mode **ya era el mismo**. Se comprobo con los flags reales del
     kernel: el toolchain de ReactOS predefine `_WIN32`, asi que los dos lados
     usan el puntero de 4 bytes. Un cambio en `sdk/include/psdk/d3dukmdt.h`
     para alinear la union de 64 bits se probo y se **revierto** por ser
     inerte dentro de ReactOS.)
- **El miniport** (`win32ss/drivers/displays/wddm_dod/`): publica su display
  (640x480x32) con `DxgkDdiQueryDisplayConfig`, valida el commit contra ese
  display (un source que no quepa en el display se rechaza), presenta con
  `DxgkDdiPresentDisplayOnly` (copia al framebuffer, checksum, callback de
  progreso **tambien en los caminos de error**), valida el `Pitch` de la
  fuente y recorta el rect contra el framebuffer, y expone contadores por
  `D3DKMTQueryAdapterInfo` (`KMTQAITYPE_UMDRIVERPRIVATE`).
- **dxgkrnl** (`drivers/wddm/dxgkrnl/dxgvidpn.c`, nuevo): el gestor de VidPn
  por adaptador (sources, targets, paths), `SetVidPnSourceOwner` real (toma la
  propiedad, commitea y presenta), el commit real con la configuracion del
  VidPn, la presentacion real y la devolucion de la propiedad al soltar el
  device. El estado se serializa con un `ERESOURCE` por adaptador (lo
  comparten varios procesos): la toma sube a `APC_LEVEL` y bloquea las APCs de
  kernel, porque el `ERESOURCE` de ReactOS entra en el depurador si se toma
  por debajo de `APC_LEVEL` (eso cuelga la regresion entera).
- **win32k** (`win32ss/gdi/ntgdi/d3dkmt.c`): el rebote de los arrays
  `pType` y `pVidPnSourceId` de `SetVidPnSourceOwner` (el macro generico no los
  rebota, y el kernel leia punteros de user mode).
- **El apitest** (`modules/rostests/apitests/dxgkrnl/DxgkrnlVidPn.c`): adaptador,
  device, propiedad de la fuente, commit, presentacion, datos privados del
  miniport y los casos de error.

**Lo que NO se hizo, y por que**:

- **El escritorio no se dibuja por dxgkrnl.** ReactOS no tiene compositor ni
  paso de presentacion del escritorio: GDI escribe directo al framebuffer del
  driver de display. No hay ninguna superficie de redireccion que pueda llamar
  a `NtGdiDdDDIPresent`. La presentacion por el path nuevo la dispara el kernel
  tras un commit correcto (que es lo verificable hoy); la integracion con el
  compositor es trabajo de R4/R5.
- `DxgkDdiEnumDisplayDevices` no se implemento porque **no existe en el SDK de
  ReactOS** (no hay `DXGK_ENUM_DISPLAY_DEVICES`): la lista de monitores sale de
  `DxgkDdiQueryDisplayConfig`.
- El path WDDM completo (allocations, fences, scheduler) es R1/R2/R3, no R0.

**Criterios de aceptacion (hito)**:

1. Las cuatro configuraciones compilan (`ninja` sin errores).
2. El apitest `DxgkrnlVidPn` da **0 fallos** en 0x600.
3. Regresion 0x600 sin perdidas: `missing=[]` y `crashed=[]`, y los fallos no
   suben de 27.
4. Regresion 0x502 igual que la linea base (el miniport no esta en la imagen
   de 5.2: la linea de 5.2 no cambia).
5. Smoke 0x600 y 0x502: `passed: true`.
6. El log de serie muestra el commit y la presentacion por el path nuevo.

---

### Fase 5.2 — R1 · Allocations (memoria, residency y sin fugas)

**Estado: cerrada** (fase de codigo, con apitest propio). Se hizo **despues que
R2** porque R2 no depende del modelo de allocations (el roadmap dice que R1, R2
y R0 son paralelizables entre si).

- **El kernel** (`drivers/wddm/dxgkrnl/dxgalloc.c`, nuevo): dos tablas, 64
  allocations (handle tokenizado `0x0d540000 | indice`) y 16 recursos
  (`0x0d550000 | indice`), con el proceso dueno y el device. Los cuatro
  callbacks (`CreateAllocation`, `DestroyAllocation`, `SetAllocationPriority` y
  `QueryAllocationResidency`) los implementa el kernel y no el miniport: el
  display-only de este arbol no tiene los DDIs de allocations de la WDDM 1.0, y
  el SDK tampoco los declara.
- **La memoria**: la reserva el kernel (`NonPagedPool`, tag `dXaM`) para las
  allocations que no traen memoria del usuario, con el tamano que dice la
  allocation estandar del tipo `EXISTINGHEAP`; la memoria del usuario no se
  toca nunca.
- **La residency con verdad**: no hay memoria de video en este camino, asi que
  una allocation con memoria esta en la del sistema
  (`RESIDENTINSHAREDMEMORY`) y una que no tiene memoria no esta residente en
  ninguna parte (`NOTRESIDENT`). La respuesta no inventa un sitio donde la
  memoria no esta.
- **Sin fugas**: el destroy del device se lleva las allocations y los recursos
  que tenian; el destroy de las allocations se lleva el recurso cuando se
  queda sin ellas; y un fallo a mitad de un create se lleva lo que ya se habia
  creado (si no, el llamante se queda con objetos que no conoce).
- **El camino de user mode** (`win32ss/gdi/ntgdi/d3dkmt.c`): los arrays que
  cruzan la frontera (los de `D3DDDI_ALLOCATIONINFO`, los de handles y el del
  estado de la residency) se rebotan a memoria de kernel y los que el kernel
  escribe se copian de vuelta al proceso. El puntero del usuario se guarda
  **antes** de rebotarlo: leer `unnamedParam1->pAllocationInfo` en modo kernel
  es leer una direccion de user mode (fallo que el codigo evitaria).
- **`OpenResource` y `QueryResourceInfo` siguen siendo stub**
  (`STATUS_NOT_SUPPORTED`): son el camino del *global share*, que necesita
  handles NT reales y una tabla de objetos compartidos entre procesos; es otra
  fase, no un olvido.
- **El apitest** (`modules/rostests/apitests/dxgkrnl/DxgkrnlAlloc.c`): crear
  un recurso con dos allocations (una con la memoria del test y otra con la que
  reserva el kernel), la residency de las dos, la prioridad, el destroy y el
  uso de un allocation ya destruido (`STATUS_INVALID_HANDLE`).

**Criterios de aceptacion (hito)**:

1. Las cuatro configuraciones compilan (`ninja` sin errores).
2. El apitest `DxgkrnlAlloc` da **0 fallos** en 0x600.
3. Regresion 0x600 sin perdidas: `missing=[]` y `crashed=[]`.
4. Regresion 0x502 igual que la linea base (la suite no va en la linea de 5.2:
   no hay dxgkrnl).
5. Smoke 0x600 y 0x502: `passed: true`.

---

### Fase 5.3 — R2 · Objetos de sincronizacion (timeout y cancelacion)

**Estado: cerrada** (fase de codigo, con apitest propio). Se hizo **antes que
R1** porque no depende del modelo de allocations (el roadmap dice que R1, R2 y
R0 son paralelizables entre si); R1 sigue pendiente.

- **El SDK** (`sdk/include/ddk/d3dkmthk.h`): el enum `D3DKMT_WAITFLAGS`
  (`WAIT_ALL`, `WAIT_TIMEOUT`, `WAIT_EXECUTION_TIMEOUT`) y el layout de
  `D3DKMT_WAITFORSYNCHRONIZATIONOBJECT` **tal como lo tiene el user mode de
  Windows** (hAdapter, hContext, ObjectCount, ObjectHandleArray[64], WaitFlags,
  Timeout en unidades de 100ns y SignalCount de salida). El layout anterior no
  cruzaba el limite de la syscall como debia, y el repositorio no admite
  inventar un ABI: el commit `a88580367ad` ya revirpó una version falsa de
  estas estructuras por lo mismo.
- **El camino de user mode**: la espera pasa a `_Inout_` (escribe
  `SignalCount`) en `sdk/include/psdk/ntgdi.h`, en el syscall de win32k
  (`win32ss/gdi/ntgdi/d3dkmt.c`, `DXG_FORWARD_INOUT`) y en el export de
  `gdi32_vista` (`win32ss/gdi/gdi32_vista/d3dkmtapi.c`).
- **El kernel** (`drivers/wddm/dxgkrnl/dxgsync.c`, nuevo): una tabla de 64
  objetos con handle tokenizado (`0x0d530000 | indice`), con referencias para
  que el slot no se reutilice con esperas pendientes, el proceso dueno y el
  device como dueno. Los dos tipos de la WDDM 1.0 (mutex binario y semaforo
  con su cuenta maxima), la espera **de todos** los objetos con plazo
  absoluto, la señal inmediata y la **cancelacion** de las esperas pendientes
  al destruir el objeto o al destruir el device. `FENCE` y `CPU_NOTIFICATION`
  (WDDM 2.0) responden `STATUS_NOT_SUPPORTED`, y un handle que no es de la
  tabla responde `STATUS_INVALID_HANDLE`.
- **El destroy del device** (`wddminterface.c`) y el **close del adapter**
  cancelan las esperas de los objetos que se van con ellos.
- **El apitest** (`modules/rostests/apitests/dxgkrnl/DxgkrnlSync.c`): crear,
  esperar con plazo (expira), senalar, esperar (pasa, con `SignalCount == 1`),
  el handle invalido, destruir y la cancelacion (el device se destruye con una
  espera pendiente y el hilo recibe `STATUS_CANCELLED`).

**Dos trampas del kernel que costaron una pasada de la regresion** (las dos
estan en el codigo de ReactOS, no en el de este arbol):

1. `KeAcquireSpinLockAtDpcLevel` **no sube el IRQL**: exige estar ya en
   `DISPATCH_LEVEL` y si no, bugcheck (`IRQL_NOT_GREATER_OR_EQUAL`, 0x9). La
   forma correcta en ReactOS es `KeRaiseIrql(DISPATCH_LEVEL, &OldIrql)` antes
   y `KeReleaseSpinLock(&Lock, OldIrql)` despues. Con el error, el
   `DxgkrnlVidPn` murio en un bugcheck al destruir el device (el bugcheck
   dejo el invitado en el depurador y el arnes lo paro por el freno de suite).
2. El **plazo absoluto** de `KeWaitForSingleObject` se compara contra el reloj
   del **sistema** (`KeQuerySystemTime`), no contra el de las interrupciones:
   `KxSetTimerForThreadWait` (`ntoskrnl/include/internal/ke_x.h`) calcula
   `SystemTime - Interval` y, si el resultado es positivo, da el plazo por
   expirado. Un plazo calculado sobre `KeQueryInterruptTime` (la escala del
   arranque) expira **al instante**.

**Criterios de aceptacion (hito)**:

1. Las cuatro configuraciones compilan (`ninja` sin errores).
2. El apitest `DxgkrnlSync` da **0 fallos** en 0x600.
3. Regresion 0x600 sin perdidas: `missing=[]` y `crashed=[]`, y los fallos no
   suben de 27 (la corrida de la fase dio 28: el unico sobre la linea base es
   el flake conocido del SCM de `LockServiceDatabase`).
4. Regresion 0x502 igual que la linea base (la suite no va en la linea de 5.2:
   no hay dxgkrnl).
5. Smoke 0x600 y 0x502: `passed: true`.

### Fase 5.4 — R3 · Planificador de GPU (contextos, prioridades y arbitraje)

**Estado: hecha** (fase de codigo, con apitest propio). Commit: `448aa191d04`.

**Lo que habia (verificado)**: las seis APIs del planificador eran stubs que
responden `STATUS_PROCEDURE_NOT_FOUND` (`drivers/wddm/dxgkrnl/wddminterface.c`:
`DxgIntCreateContext`, `DxgIntDestroyContext`, `DxgIntGetContextSchedulingPriority`,
`DxgIntRender`, `DxgIntSetContextSchedulingPriority` y `DxgIntWaitForIdle`). Lo
que **si** existia era todo el camino: win32k reenvia las seis con
`DXG_FORWARD_INOUT`/`DXG_FORWARD_IN` (`win32ss/gdi/ntgdi/d3dkmt.c:677,751,793,
1035,1109,1239`), `gdi32.dll` las exporta (`win32ss/gdi/gdi32/gdi32.spec:622,659,
673`) y la tabla de callbacks de `dxgkrnl` tiene los huecos
(`sdk/include/reactos/rddm/rxgkinterface.h:406-441`). Faltaba **la semantica**,
que es lo que hace esta fase.

**Decisiones (y por que)**:

1. **El planificador es del kernel** (como R1 y R2): el miniport de display-only
   no tiene GPU, y el SDK de este arbol **no define** las estructuras de los
   callbacks de contexto (`DXGKDDI_RENDER`, `DXGKDDI_CREATECONTEXT` y
   `DXGKDDI_DESTROYCONTEXT` son solo typedefs de puntero en
   `sdk/include/ddk/d3dkmddi.h:1911-1917`). El modelo Win8+ (colas de hardware
   `DxgkDdiCreateHardwareQueue` y callbacks de scheduler
   `DxgkSqmSetSchedulerCallbackState`) es WDDM 2.0 y este arbol es WDDM 1.0.
2. **La prioridad es la de las clases del SDK**: `D3DKMT_SCHEDULINGPRIORITYCLASS`
   (`sdk/include/ddk/d3dkmthk.h:4224-4231`) tiene seis valores (IDLE=0,
   BELOW_NORMAL=1, NORMAL=2, ABOVE_NORMAL=3, HIGH=4, REALTIME=5) y el numero
   mas alto es el mas importante. El kernel acepta 0..5 y rechaza el resto con
   `STATUS_INVALID_PARAMETER`.
3. **La GPU es un recurso de un solo contexto**: el adaptador guarda que
   contexto lo tiene (`GpuOwnerContext` en `DXGKRNL_ADAPTER_ENTRY`). Un envio a
   un contexto con **mas** prioridad lo expulsa (preempcion) y se sirve en el
   acto; un envio a un contexto con la misma o menos prioridad **espera** en la
   cola de su contexto. `D3DKMTWaitForIdle` drena las colas sirviendo el trabajo
   pendiente por orden de prioridad y, a igualdad, por antiguedad del envio mas
   viejo y luego por handle.
4. **La salida observable es `D3DKMT_RENDER.QueuedBufferCount`**, que es el
   campo real del API (cuantos buffers de DMA hay en el contexto despues del
   envio): 0 significa que el envio se sirvio en el acto y 1 (o mas) que el
   contexto esta esperando. Con eso el test ve la competencia sin inventar
   ningun API.
5. **No hay motor de comandos, y no se inventa**: el contexto no tiene buffer de
   comandos (`pCommandBuffer = NULL`, `CommandBufferSize = 0`), el render con un
   rango de comandos se rechaza con `STATUS_INVALID_PARAMETER` y el render
   devuelve vacios el buffer de comandos siguiente y las listas de allocations.
   Ejecutar los comandos (y el buffer de comandos en el espacio del usuario) es
   del path de hardware (R4/R7).

**El kernel** (`drivers/wddm/dxgkrnl/dxgsched.c`, nuevo): una tabla de 64
contextos con handle tokenizado (`0x0d560000 | indice`), el proceso dueno y el
device como dueno; la cola de envios por contexto; el dueno de la GPU por
adaptador; los contadores de envios y de ejecuciones; y el drain. Los contextos
se van con el device (y con el cierre del adapter).

**Dos arreglos de SDK que la fase necesita**:

1. `sdk/include/reactos/rddm/rxgkinterface.h`: los typedefs de
   `DXGADAPTER_CREATECONTEXT` y `DXGADAPTER_GETCONTEXTSCHEDULINGPRIORITY`
   llevaban `const` en el puntero, y esas dos APIs **escriben** (el handle del
   contexto y la prioridad). Con el `const` no se pueden escribir.
2. `sdk/include/psdk/ntgdi.h`: `NtGdiDdDDIRender` era `_In_`, pero el kernel
   escribe `QueuedBufferCount` (y el resto de salidas). La syscall pasa a
   `_Inout_`, como ya se hizo con la espera de R2.

**El apitest** (`modules/rostests/apitests/dxgkrnl/DxgkrnlSched.c`): crear los
dos contextos, el round trip de la prioridad, la competencia (el contexto con la
prioridad REALTIME expulsa al otro y el de la prioridad NORMAL espera: 0, 0, 1,
2 buffers en cola), el drain (despues, 0), la competencia al reves, el rango de
comandos invalido, la prioridad invalida, el handle invalido y el contexto
destruido.

**Criterios de aceptacion (hito)**:

1. Las cuatro configuraciones compilan (`ninja` sin errores).
2. El apitest `DxgkrnlSched` da **0 fallos** en 0x600.
3. Regresion 0x600 sin perdidas: `missing=[]` y `crashed=[]`, y los fallos no
   suben de 27 (la corrida de la fase dio 28: el unico sobre la linea base es
   el flake conocido del SCM de `LockServiceDatabase`).
4. Regresion 0x502 igual que la linea base (la suite no va en la linea de 5.2:
   no hay dxgkrnl).
5. Smoke 0x600 y 0x502: `passed: true`.

**Lo que dio la corrida (verificada con comandos)**:

- Apitest `DxgkrnlSched`: **33 checks, 0 fallos**, 0 saltados. El log del kernel
  muestra el arbitraje: `context d560001 served its submission (priority 2)`,
  `context d560002 preempts d560001 (priority 5 > 2)`, `context d560001 waits in
  the queue (priority 2, 1 pending)` (y `2 pending`), `drain serves 2 packets of
  context d560001 (priority 2)`.
- Regresion 0x600 (`/tmp/opencode/rt600fin2`): **78 suites, 8133 checks, 32
  fallos**, `missing=[]`, `crashed=[]`, sin asserts del heap y sin "Unhandled
  exception". Los 32 son los 27 de la linea base (menos el condicional
  inestable de `ServiceNetwork`, que no salio) mas **6** de
  `SetConsoleWindowInfo` (el flake conocido de esa suite, entre 0 y 10).
  Ninguno nuevo. La aritmetica de la linea: 8093 + 33 = **8126** checks (los 7
  de mas son los checks que `ServiceNetwork` ejecuta cuando el socket llega a
  tiempo).
- Regresion 0x502 (`/tmp/opencode/rt502fin`): **70 suites, 7796 checks, 28
  fallos**, `missing=[]`, `crashed=[]`: los 27 de la linea base mas el **1
  condicional** de `LockServiceDatabase`. La suite nueva **no corre** en 5.2
  (va guardada por la existencia del miniport).
- Smokes: 0x600 `passed: true` (version 6.0) y 0x502 `passed: true` (version
  5.2).
- **Un flake nuevo que hay que separar de esta fase**: una corrida de las cinco
  de esta fase (la primera del arbol final) se quedo colgada en la suite
  `ServiceArgs`: el heap del RTL detecto corrupcion
  (`HEAP: rebuilding the free list and the free hint bitmap`), luego
  `Releasing critical section not owned!` y un AV en el work item de RPC del
  SCM (`Exception 0xc0000005 while executing IO work item`), y el cliente se
  quedo esperando el servicio. Las otras cuatro corridas de la misma fase
  pasaron `ServiceArgs` con 817 checks y 0 fallos, y el arbol no toca el SCM
  (el unico cambio de win32k es la anotacion `_Inout_` del render y el arreglo
  del puntero de kernel de la seccion siguiente). Queda documentado como
  **§4.14** del handoff, abierto: es un bug del SCM, no de esta fase.

### Fase 5.4 bis — el puntero de kernel que se devolvia al usuario

**Estado: hecho** (arreglo pequeno, commit aparte). Commit: `5c24dfa3a5f`.

Al verificar la Fase 5.4 se reviso el camino de rebote de las allocations
(`win32ss/gdi/ntgdi/d3dkmt.c`, `NtGdiDdDDICreateAllocation`, el de la Fase 5.2)
y aparecio una fuga de direcciones de kernel:

1. La peticion del usuario trae el puntero al array de allocations
   (`Request.pAllocationInfo`) y el puntero a la allocation estandar
   (`Request.pStandardAllocation`, en la misma union que
   `pPrivateDriverData`).
2. El camino de user mode rebota los dos a memoria de kernel para que el
   provider no vea punteros del usuario.
3. Al terminar, la peticion modificada se copiaba de vuelta al proceso **con
   los punteros de kernel dentro** (`Request.pAllocationInfo = AllocationInfo`,
   `Request.pStandardAllocation = StandardAllocation`): el proceso recibia las
   direcciones de dos bloques del pool del kernel. No es memoria del kernel, pero
   es una direccion del kernel en manos del usuario (y el heap del kernel la
   distingue: es la clase de fuga que un ASLR de kernel no puede tapar).

El arreglo: antes de copiar la peticion de vuelta, los punteros vuelven a ser
los del usuario (los que se guardaron **antes** de rebotarlos). El contenido de
los arrays y de la allocation estandar se sigue copiando de vuelta igual que
antes, asi que el camino funcional no cambia.

Verificado con la misma regresion de la fase (0x600: 78 suites, 32 fallos, sin
perdidas ni crashes; 0x502: 70 suites, 28 fallos; smokes PASS) y con la suite
`DxgkrnlAlloc` (17 checks, 0 fallos), que es la que recorre ese camino.

---

## 5. Puertas de verificacion (obligatorias en cada PR)

1. Las cuatro configuraciones compilan. Recordar: los fallos de enlace de la
   variante 0x600 **solo** aparecen con `DLL_EXPORT_VERSION=0x600`, asi que
   compilar 0x502 no prueba que compile 0x600.
2. `python3 tools/nt6/smoke.py --iso <iso> --profile session --timeout 180
   --json-out <json>` -> `passed: true`.
3. Regresion sobre el sistema instalado:
   `python3 tools/nt6/regtest.py --iso <iso> --two-stages --timeout 1200
   --json <json> --serial-log <log> --work-dir <dir>` -> 78 suites,
   >= 8126 tests, <= 38 fallos (los 27 estables + los condicionales
   documentados: hasta 10 de `SetConsoleWindowInfo` y 1 de
   `LockServiceDatabase`), `missing=[]`, `crashed=[]`.
   Referencia de linea base: `regtest-baseline.json`, clave
   `0x600-nt6-instalado`.
   - La variante 0x502 tiene su propia linea base: **70 suites, >= 7796 tests,
     <= 28 fallos** (los 27 estables + el condicional del SCM), `missing=[]`,
     `crashed=[]`.
   - Si la regresion se cuelga, el arnes la corta a los 300 s sin crecer el log
     (`STALL_TIMEOUT`) y la reporta como `finished=False` con la suite que
     faltaba en `sin resumen`: eso es un **cuelgue real**, no un timeout.
   - Una suite colgada **no pierde la corrida**: el lanzador la lanza con
     `dbgprint --process --timeout 180`, que mata el proceso (y todo su
     arbol) al vencer el plazo, y el arnes tiene `--suite-timeout 240` como
     freno de emergencia para cuando el invitado entero esta colgado.
4. El test propio del PR.
5. `git status` y `git diff` revisados antes de commitear; stagear solo lo
   intencionado.

---

## 6. Estrategia de agentes

El limite de contexto del modelo (~250k) hace que los agentes que heredan un
contexto grande fallen con `Bad Request: Invalid request`. Reglas:

- **Un agente por PR, en serie.** Nunca dos agentes en vuelo.
- El brief es **autocontenido**: rutas y numeros de linea exactos, el
  objetivo, los criterios de aceptacion y **un techo de lectura explicito**
  ("no leas mas de estos ficheros").
- Perfiles: `architect` para la fase 4.2 (la reconciliacion de los dos
  modelos), `cpp-reviewer` para el C de drivers (memoria y contrato del
  IOCTL), `security-reviewer` para la fase 4.2 (el IOCTL es un limite
  kernel/user), `tdd-guide` para el test del handshake.
- En el brief, prohibido: inventar APIs WDDM que no esten en las cabeceras
  portadas, y escribir documentacion.
- **La sesion principal re-verifica siempre**: ningun diff de agente se acepta
  sin recompilar y sin re-ejecutar las puertas de la seccion 5.

---

## 7. Riesgos transversales

| Riesgo | Mitigacion |
| --- | --- |
| `d3dkmddi.h` entra por el PCH de todo win32k | Regresion completa obligatoria en cada PR, no solo en el final |
| El prototipo nunca se compilo | El PR1 se trata como exploratorio; se espera que salgan errores |
| Colision de `dispmprt.h` con `videoprt.h` | Revisar en el primer build; si choca, aislar por versionado |
| Las exports de D3DKMT muertas las detecta una app, no un test | Test propio de la fase 4.5 (`D3dkmtContract`), que recorre el contrato de las 57 exports desde user mode |
| El PnP de display de ReactOS y el de DxgKrnl son distintos | Costura a resolver explicitamente en la fase 4.3, no se improvisa |
| `ntoskrnl/io/iomgr/rwverify.c` sigue untracked | No tocarlo, no commitearlo. Es debris de una sesion anterior |

---

## 8. Documentos relacionados

- `MATRIZ-SOPORTE.md` — estado por area y desviaciones (D1..D15)
- `BASELINE-TESTS.md` — linea base de la regresion
- `REGTEST.md` — como se ejecuta el arnes
- `regtest-baseline.json` — baseline machine-readable
- `WDDM-ROADMAP.md` — camino a WDDM completo con GPU
- `HANDOFF-AI.md` — prompt de traspaso para sesiones con otro modelo
- `/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md` — plan maestro
