# Etapa 5 del plan: controladores y servicios del ejecutivo

Esta es la definicion de la **Etapa 5** del plan original
(`/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md`): "Controladores y servicios
del ejecutivo". El objetivo del plan es "reducir las dependencias que impiden
introducir un kernel NT 6.0", y la salida verificable es "inventario de
dependencias del kernel cerrado para el conjunto de funcionalidades objetivo;
controladores criticos probados contra las nuevas interfaces".

**Aviso de numeracion**: las "Fases 5.1 a 5.4" que aparecen en
`HANDOFF-AI.md` y en `WDDM-ROADMAP.md` son sub-fases de la **Etapa 4**
(graficos: R0, R1, R2 y R3) y estan cerradas. La Etapa 5 del plan es otra
cosa: la de los controladores y del ejecutivo. Esta es la primera rebanada de
ella.

## 1. Que exige el plan, y que hay ya

| Punto del plan | Estado | Evidencia |
| --- | --- | --- |
| Auditar los contratos de `ntoskrnl.exe`, HAL y los controladores | parcial | `CONTRATOS-NT6.md` cubre C1-C13 (estructuras, syscalls, loader) y `MATRIZ-SOPORTE.md` las desviaciones D1-D18. Las 24 syscalls NT6 de `ntoskrnl/include/sysfuncs.h` estan implementadas. Falta el inventario por driver (que IRPs maneja cada uno y que delta de Vista se le aplica) |
| Adaptar primero los controladores propios de ReactOS y los de arranque | 1 de ~20 | Solo `dxgkrnl` y el miniport `wddm_dod`. Siguen en contrato NT5.2: `classpnp`, `disk`, `cdrom`, `ramdisk`, `storport`, `scsiport`, `partmgr`, `fdc`, `pci`, `pcix`, `acpi`, `usbport`, `usbhub`, `hidclass`, `videoprt`, `vgavideo`, `processr` y el HAL (`hal/halx86/*/halpnpdd.c`) |
| Revisar interfaces de I/O, PnP, energia, seguridad, memoria y sincronizacion | parcial | Sincronizacion NT6 hecha (keyed events en `ntoskrnl/ex/keyedevt.c`). Falta PnP (hecho aqui, seccion 2), energia, seguridad (falta MIC: solo el struct en `sdk/include/psdk/setypes.h:1072`, sin ACE ni kernel) y memoria |
| Implementar las primitivas nuevas requeridas por los componentes anteriores | parcial | Hecho: las 24 syscalls NT6. Pendiente: devprops (esta fase) y `KeGetProcessorIndexFromNumber`, declarado en `sdk/include/xdk/kefuncs.h:1342` y sin implementar |
| Crear pruebas de compatibilidad para controladores NT 5.2 y NT 6.0 | parcial | El patron de prueba de contrato existe (9 suites de dxgkrnl). No hay ninguna prueba de PnP: no existe `modules/rostests/apitests/pnp` y `modules/rostests/kmtests/ntos_io` no menciona ningun `IRP_MN_*` |

## 2. Rebanada E5.1: el contrato de propiedades de dispositivo (DEVPKEY)

### 2.1 Por que esta rebanada

Windows Vista sustituyo las propiedades de dispositivo por **claves
DEVPKEY** (`DEVPROPKEY` = un GUID de formato mas un id de propiedad). ReactOS
solo tiene el contrato antiguo, que son indices numericos:

- En el kernel: `DEVICE_REGISTRY_PROPERTY` (`sdk/include/xdk/iotypes.h:1190`),
  con 23 valores, y la API `IoGetDeviceProperty()`
  (`ntoskrnl/io/pnpmgr/pnpmgr.c:1382`).
- En user mode: `CM_DRP_*` (`sdk/include/psdk/cfgmgr32.h:676`) y `SPDRP_*`,
  con `SetupDiGetDeviceRegistryPropertyW()`
  (`dll/win32/setupapi/devinst.c:3513`) y `CM_Get_DevNode_Registry_PropertyW()`
  (`dll/win32/setupapi/cfgmgr.c:3473`).

Lo que falta es la capa de Vista:

- El kernel declara `IoGetDevicePropertyData` e `IoSetDevicePropertyData`
  (`sdk/include/xdk/iofuncs.h:2412` y `:2426`) pero las dos estan en
  `sdk/lib/drivers/ntoskrnl_vista/io.c:83,101,117` devolviendo
  `STATUS_NOT_IMPLEMENTED`.
- `setupapi` declara `SetupDiGetDevicePropertyW`
  (`sdk/include/psdk/setupapi.h:1664`) pero no lo implementa, y no existen
  `SetupDiSetDevicePropertyW` ni la familia `CM_Get_DevNode_PropertyW` /
  `CM_Set_DevNode_PropertyW`.
- `cfgmgr32.dll` es solo un reenviador a `setupapi`
  (`dll/win32/cfgmgr32/cfgmgr32.spec`), asi que las APIs nuevas tienen que
  salir de `setupapi` y reenviarse desde ahi.

Las cabeceras de DEVPKEY ya estan en el arbol: `sdk/include/psdk/devpropdef.h`
(los tipos) y `sdk/include/psdk/devpkey.h` (192 claves). No hay que inventar
nada.

### 2.2 Que se implementa

**Kernel**

1. `IoGetDevicePropertyData()` e `IoSetDevicePropertyData()` reales en
   `sdk/lib/drivers/ntoskrnl_vista/io.c`, con la tabla DEVPKEY a propiedad.
   La lectura se apoya en `IoGetDeviceProperty()`; la escritura, en la clave
   de instancia del dispositivo (el camino de lectura ya existe:
   `PnpDeviceObjectToDeviceInstance()` en
   `ntoskrnl/io/pnpmgr/pnpmgr.c:1197`).
2. Un control nuevo de `NtPlugPlayControl` que lleva la DEVPKEY hasta el
   kernel, siguiendo el patron de `PlugPlayControlProperty`
   (`ntoskrnl/io/pnpmgr/plugplay.c:490`, que resuelve la instancia a objeto de
   dispositivo con `IopGetDeviceObjectFromDeviceInstance()`).
3. Exportar las dos APIs en `ntoskrnl/ntoskrnl.spec`, que hoy solo exporta
   `IoGetDeviceProperty` (`:418`).

**User mode**

4. Dos operaciones RPC nuevas en `sdk/include/reactos/idl/pnp.idl` y su
   implementacion en `base/services/umpnpmgr/rpcserver.c`, que llegan al
   kernel por el control nuevo.
5. `CM_Get_DevNode_PropertyW()` y `CM_Set_DevNode_PropertyW()` en
   `dll/win32/setupapi/cfgmgr.c`, y `SetupDiGetDevicePropertyW()` y
   `SetupDiSetDevicePropertyW()` en `dll/win32/setupapi/devinst.c`.
6. Los reenviadores de `CM_Get_DevNode_PropertyW` y
   `CM_Set_DevNode_PropertyW` en `dll/win32/cfgmgr32/cfgmgr32.spec`.
7. Las declaraciones en `sdk/include/psdk/setupapi.h` y
   `sdk/include/psdk/cfgmgr32.h`.

**Pruebas**

8. Una suite propia `PnpDevProps` con el patron de dxgkrnl
   (`modules/rostests/apitests/<suite>/` con `test.c`, `testlist.c` y
   `CMakeLists.txt`, mas el alta en `modules/rostests/apitests/CMakeLists.txt`
   y en `boot/bootdata/livecd/nt6regtest.cmd`).

### 2.3 La tabla DEVPKEY

El fmtid de las propiedades de dispositivo es
`{a45c254e-df1c-4efd-8020-67d146a850e0}`. La tabla une cada DEVPKEY con la
propiedad antigua que ReactOS si sabe dar, con su tipo de registro y con su
tipo DEVPROP.

| DEVPKEY | pid | Propiedad en el kernel | Propiedad en user mode | Registro | DEVPROP |
| --- | ---: | --- | --- | --- | --- |
| `DEVPKEY_Device_DeviceDesc` | 2 | `DevicePropertyDeviceDescription` | `CM_DRP_DEVICEDESC` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_HardwareIds` | 3 | `DevicePropertyHardwareID` | `CM_DRP_HARDWAREID` | `REG_MULTI_SZ` | `STRING_LIST` |
| `DEVPKEY_Device_CompatibleIds` | 4 | `DevicePropertyCompatibleIDs` | `CM_DRP_COMPATIBLEIDS` | `REG_MULTI_SZ` | `STRING_LIST` |
| `DEVPKEY_Device_Service` | 6 | **no soportada** | `CM_DRP_SERVICE` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_Class` | 9 | `DevicePropertyClassName` | `CM_DRP_CLASS` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_ClassGuid` | 10 | `DevicePropertyClassGuid` | `CM_DRP_CLASSGUID` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_Driver` | 11 | `DevicePropertyDriverKeyName` | `CM_DRP_DRIVER` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_Manufacturer` | 13 | `DevicePropertyManufacturer` | `CM_DRP_MFG` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_FriendlyName` | 14 | `DevicePropertyFriendlyName` | `CM_DRP_FRIENDLYNAME` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_LocationInfo` | 15 | `DevicePropertyLocationInformation` | `CM_DRP_LOCATION_INFORMATION` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_UpperFilters` | 19 | **no soportada** | `CM_DRP_UPPERFILTERS` | `REG_MULTI_SZ` | `STRING_LIST` |
| `DEVPKEY_Device_LowerFilters` | 20 | **no soportada** | `CM_DRP_LOWERFILTERS` | `REG_MULTI_SZ` | `STRING_LIST` |
| `DEVPKEY_Device_BusTypeGuid` | 21 | `DevicePropertyBusTypeGuid` | `CM_DRP_BUSTYPEGUID` | `REG_BINARY` | `GUID` |
| `DEVPKEY_Device_EnumeratorName` | 24 | `DevicePropertyEnumeratorName` | `CM_DRP_ENUMERATOR_NAME` | `REG_SZ` | `STRING` |
| `DEVPKEY_Device_Address` | 30 | `DevicePropertyAddress` | `CM_DRP_ADDRESS` | `REG_DWORD` | `UINT32` |
| `DEVPKEY_Device_RemovalPolicy` | 33 | `DevicePropertyRemovalPolicy` | `CM_DRP_REMOVAL_POLICY` | `REG_DWORD` | `UINT32` |
| `DEVPKEY_Device_InstallState` | 36 | `DevicePropertyInstallState` | `CM_DRP_INSTALL_STATE` | `REG_DWORD` | `UINT32` |

Las claves que el kernel no sabe dar devuelven `STATUS_NOT_SUPPORTED`, que es
la respuesta honesta: el plan prohibe simular capacidades ausentes.

### 2.4 Donde viven los datos

ReactOS no tiene la base de datos de propiedades de Vista, que es del kernel.
Los datos viven en el registro, en la clave de instancia del dispositivo
(`HKLM\SYSTEM\CurrentControlSet\Enum\<clase>\<instancia>`), con los nombres
de valor que ya usa el PnP: `DeviceDesc`, `HardwareId`, `CompatibleIDs`,
`Service`, `Class`, `ClassGUID`, `Driver`, `Mfg`, `FriendlyName`,
`LocationInformation` (los escribe el servicio PnP en
`base/services/umpnpmgr/rpcserver.c:1953-1993`).

Por eso el camino de lectura del kernel puede apoyarse en
`IoGetDeviceProperty()`, que ya lee esas mismas claves a traves de
`PiGetDeviceRegistryProperty()` (`ntoskrnl/io/pnpmgr/pnpmgr.c:1291`).

**Desviacion que esto introduce**: el almacen de propiedades es la clave de
instancia del registro y no una base de datos del kernel. Se anotara como
desviacion en `MATRIZ-SOPORTE.md`.

### 2.5 Criterios de aceptacion

Se escriben antes del cambio, como manda el handoff.

1. Las cuatro configuraciones siguen compilando (`0x502`, `0x600`, `0x502` con
   NT6 y `0x600` con NT6). En concreto, `ninja bootcdregtest` en
   `/home/demox/build-nt6-regtest-nt6` y en `/home/demox/build-nt6-regtest`.
2. La regresion del 0x600 da **79 suites** (78 + `PnpDevProps`), con la suite
   nueva en **0 fallos**, `missing=[]` y `crashed=[]`, y los 27 fallos
   estables de siempre mas los condicionales conocidos.
3. La suite nueva comprueba, como minimo:
   - la lectura de `DEVPKEY_Device_DeviceDesc` y
     `DEVPKEY_Device_FriendlyName` de un devnode real, con el tipo DEVPROP
     correcto;
   - que un buffer pequeno devuelve `ERROR_INSUFFICIENT_BUFFER` y el tamano
     necesario;
   - que una DEVPKEY que no existe devuelve error y no un valor inventado;
   - el viaje de ida y vuelta de la escritura: escribir y volver a leer.
4. El smoke de arranque sigue dando PASS.

### 2.6 Plan de commits

| Commit | Contenido |
| --- | --- |
| E5.1 | Kernel: `IoGetDevicePropertyData`, `IoSetDevicePropertyData`, el control de `NtPlugPlayControl` y los exports |
| E5.2 | User mode: el IDL, el servicio PnP, `setupapi`, `cfgmgr32` y las cabeceras |
| E5.3 | La suite `PnpDevProps` y su registro en el arnes |
| E5.4 | Documentacion: esta seccion, los hashes en `HANDOFF-AI.md` y la desviacion en `MATRIZ-SOPORTE.md` |

## 3. Que sigue despues de E5.1

- **E5.2**: la maquina de estados de `IRP_MN_START_DEVICE`. Hoy
  `PiIrpStartDevice()` (`ntoskrnl/io/pnpmgr/pnpirp.c:95,104`) tira el estado
  que devuelve el driver, y el propio codigo admite que Vista lo hace
  asincrono (`pnpirp.c:103,191`). `PNP_DEVICE_STATE_DONT_START` no existe en
  el arbol.
- **E5.3**: el contrato de `IRP_MN_READ_CONFIG` / `IRP_MN_WRITE_CONFIG` con
  el tamano de las listas CM de 32 y 64 bits (la macro
  `sizeofCmResourceList` de Vista no esta en el arbol).
- **E5.4**: el inventario por driver (el criterio de salida de la etapa) en
  `ETAPA5.md`, driver a driver, con que IRPs maneja cada uno y que delta de
  Vista se le aplica.
