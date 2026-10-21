# KSE version lie: shim por modulo del llamante

## Que fallaba

El shim "versionlie" (`ntoskrnl/kse/versionlie.c`) se registraba en el motor
KSE, pero **nunca se aplicaba**:

- `KsepGetShimForDriver()` devuelve `STATUS_NOT_IMPLEMENTED`
  (`ntoskrnl/kse/kse.c:78`), asi que `KseDriverLoadImage()` (que se llama en
  cada carga de driver, `ntoskrnl/io/iomgr/driver.c:909`) nunca encuentra un
  shim.
- `KseShimDatabaseBootInitialize()` esta sin implementar: el SDB
  (`media/sdb/drvmain.xml`, que mapea `nv4_mini.sys` a `KmVlShim`) se compila
  a `drvmain.sdb` y se copia a `reactos/AppPatch`, pero **nadie lo parsea** en
  runtime.
- Las colecciones de exportacion (`KseCollectionNtExport`) no se aplican: el
  motor solo atiende `KseCollectionCallback` con `KseHookIRPCallback`
  (`kse.c:115`).

El mismo codigo existe, incompleto, en las ramas longhorn de referencia
(`ReactOS-NT6.0` rama `longhorn-nvidia-uacpi-kshim`, `ntoskrnl/kse/kse.c`): no
es un fallo de portabilidad, es una funcion sin terminar.

Consecuencia practica: el driver NVIDIA ve la version real del sistema. Con la
base NT 5.2 eso es correcto, pero en la variante NT 6.0 el driver veria 6.0 y
podria negarse a funcionar.

## Lo que hace ahora

La mentira se decide por el **modulo del llamante**, no por la tabla de
exports:

- `KseShouldLieToCaller(CallerAddress)` (kernel, `ntoskrnl/kse/versionlie.c`)
  busca el modulo cargado que contiene esa direccion en
  `PsLoadedModuleList` y comprueba su nombre contra la lista de drivers
  exentos.
- `PsGetVersion()` (`ntoskrnl/ps/psmgr.c`) y `RtlGetVersion()`
  (`ntoskrnl/rtl/misc.c`) consultan esa funcion y, si el llamante esta exento,
  reportan 5.2.3790 en lugar de la version real del sistema.
- El resto del sistema sigue viendo la version real: en la variante NT 6.0,
  6.0.6002.

### Lista de drivers exentos

Por defecto incluye `nv4_mini.sys`, que es el driver que el SDB mapea a este
shim (`media/sdb/drvmain.xml`).

Se puede ampliar de dos formas:

- En el arranque, con el valor de registro

  ```
  HKLM\SYSTEM\CurrentControlSet\Control\Kse\VersionLieDrivers
  ```

  (`REG_MULTI_SZ`, un nombre de driver por entrada). Los valores del registro
  se **anaden** a la lista por defecto.
- En tiempo de ejecucion, con la API exportada `KseAddVersionLieDriver()`
  (`sdk/include/ndk/ksefuncs.h`). Solo acepta el **nombre del propio modulo
  del llamante**: un modulo no puede registrar a otro, para que ningun driver
  pueda cambiar lo que el kernel le dice a un tercero. Para exentar a un driver
  que no se registra solo, hay que usar el registro.

  Esta API es una extension de ReactOS: no existe en Windows. Por eso no va
  versionada en `ntoskrnl.spec` (si lo estuviera, el test kernel-mode no
  podria enlazarla en los builds 0x502).

## Donde se inicializa la lista

La lista se inicializa en `KseInitialize()` (`ntoskrnl/kse/kse.c`), **antes**
de los retornos tempranos del motor (modo seguro, verificador, sin base de
datos de drivers). Asi el shim funciona aunque el motor KSE no llegue a
registrar sus shims, que es justamente el caso que dejaba al driver NVIDIA
sin proteccion.

El kernel lee la clave del registro con `NtQueryValueKey` y la clase
`KeyValuePartialInformation` (con `KeyValueBasicInformation` el buffer
devuelve el nombre del valor en lugar de su contenido). La lista en el
registro se ha validado inyectando temporalmente un valor `REG_MULTI_SZ` en
la hive del LiveCD y comprobando la traza:

```
KSE: version lie enabled for 'nv4_mini.sys'
KSE: version lie enabled for 'nt6_selftest.sys'
KSE: version lie driver count 2
```

## Limites conocidos

- Un driver que lea `SharedUserData` o el PEB directamente, en vez de llamar a
  `PsGetVersion()`/`RtlGetVersion()`, **no** queda cubierto. Es el caso del
  componente en modo usuario del driver (`nv4_disp.dll`): ntdll lee la version
  del PEB, que lo rellena el kernel al crear el proceso
  (`ntoskrnl/mm/ARM3/procsup.c:655`). Cubrirlo exige mentir por proceso (PEB y
  copia de `SharedUserData`), que es trabajo aparte.
- La lista es de nombres de modulo: si el driver se carga con otro nombre, hay
  que registrar ese nombre.
- La busqueda del modulo del llamante recorre `PsLoadedModuleList` con su
  spin lock (`PsLoadedModuleSpinLock`), porque el loader libera las entradas
  al descargarlas. Solo se recorren los modulos del kernel: un modulo en modo
  usuario nunca coincide, y la comprobacion `CallerAddress <
  MmHighestUserAddress` lo descarta antes de tomar ningun lock.
- La mentira no cambia la cadena de CSD ni el service pack: el driver ve la
  version 5.2.3790 pero el texto de service pack sigue siendo el real.

## Verificacion

En el arbol (kernel + test kernel-mode):

```sh
python3 tools/nt6/smoke.py --iso <build>/bootcd.iso --timeout 150 --expect-nt-version 6.0
grep "KSE: version lie" <build>/nt6-smoke-serial.log
```

El test kernel-mode `modules/rostests/kmtests/ntos_ps/PsGetVersion.c`
(`kmtest.exe -t PsGetVersion`) registra el propio driver como exento y
comprueba que a partir de ahi `PsGetVersion()` y `RtlGetVersion()` devuelven
5.2.3790, mientras que antes de registrarse devuelven la version real.

En el target de gaming (NVIDIA 353.62):

1. Desplegar el kernel con la variante NT 6.0 (ver `docs/nt6/BASELINE.md`).
2. Confirmar en el registro la lista de exentos:

   ```
   reg query HKLM\SYSTEM\CurrentControlSet\Control\Kse
   ```

3. Comprobar que el driver carga y que su log no muestra un rechazo por
   version. El driver deja traza en su propio log; ademas el kernel imprime
   `KSE: version lie enabled for '...'` cuando se aplica la exencion.
4. Si el driver se quejase de la version, anadir su nombre a
   `VersionLieDrivers` y reiniciar.

## Nota sobre la base de gaming

En la base NT 5.2 (el target de gaming actual) la lista no cambia nada: el
sistema ya reporta 5.2.3790, que es exactamente lo que el driver espera. La
funcionalidad solo importa en la variante NT 6.0.
