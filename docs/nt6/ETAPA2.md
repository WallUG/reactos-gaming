# Etapa 2 — Bibliotecas de usuario (Win32)

Primera vertical de la Etapa 2: la familia de informacion de fichero por
handle de Windows Vista/Server 2008.

## S1 — `SetFileInformationByHandle`

`kernel32` exportaba `SetFileInformationByHandle` como stub de version 0x600+
(`dll/win32/kernel32/kernel32.spec`), de modo que cualquier aplicacion Vista
que la usara fallaba al resolverla. Ahora esta implementada.

- `dll/win32/kernel32/kernel32_vista/SetFileInformationByHandle.c`: traduce
  `FILE_INFO_BY_HANDLE_CLASS` a `FILE_INFORMATION_CLASS` y llama a
  `NtSetInformationFile`.
- Export en `kernel32.spec` (version 0x600+, como el resto de la API Vista) y
  en `kernel32_vista.spec`. El objeto se compila en `kernel32_vista_static`, que
  esta enlazado tanto en `kernel32` como en `kernel32_vista`, igual que
  `GetFileInformationByHandleEx`.
- Test de API: `modules/rostests/apitests/kernel32/SetFileInformationByHandle.c`
  (`kernel32_apitest -t SetFileInformationByHandle`).

### Clases soportadas

| `FILE_INFO_BY_HANDLE_CLASS` | `FILE_INFORMATION_CLASS` | Estado |
| --- | --- | --- |
| `FileBasicInfo` | `FileBasicInformation` | si |
| `FileRenameInfo` | `FileRenameInformation` | si, con conversion de ruta DOS a NT |
| `FileNameInfo` | - | `ERROR_INVALID_PARAMETER` |
| `FileDispositionInfo` | `FileDispositionInformation` | si |
| `FileEndOfFileInfo` | `FileEndOfFileInformation` | si |
| `FileAllocationInfo` | `FileAllocationInformation` | si |
| `FileStandardInfo` | - | `ERROR_INVALID_PARAMETER` |
| `FileStreamInfo` | - | `ERROR_INVALID_PARAMETER` |
| `FileCompressionInfo` | - | `ERROR_INVALID_PARAMETER` |
| `FileIdInfo` | - | `ERROR_INVALID_PARAMETER` |

`FileNameInfo` no se puede reenviar tal cual: un `FILE_NAME_INFO` no es un
`FILE_RENAME_INFORMATION` (el nombre esta en otro offset y no hay directorio
raiz), asi que se rechaza en lugar de pasar un búfer con otra disposicion al
kernel. `FileRenameInfo` si se acepta: el nombre se convierte de ruta DOS a
ruta NT (`RtlDosPathNameToNtPathName_U_WithStatus`) y se reconstruye el
`FILE_RENAME_INFORMATION`.

El enum `FILE_INFO_BY_HANDLE_CLASS` de este arbol no incluye los valores de
Windows 8 en adelante (`FileStorageInfoEx`, `FileLinkInfo`), asi que esas
clases no se pueden expresar todavia. `FileStandardInfo` y `FileStreamInfo` no
se pueden establecer en Windows tampoco (el kernel no las soporta para
escritura: `IopSetOperationLength` las marca como no soportadas).

## S2 — `GetFileInformationByHandleEx` completada

Las seis clases que devolvian `ERROR_CALL_NOT_IMPLEMENTED` se han revisado
contra las clases NT que el kernel soporta (`IopQueryOperationLength`):

| Clase | Estado | Motivo |
| --- | --- | --- |
| `FileRenameInfoEx` | implementada | el layout Ex es el mismo que el de `FILE_RENAME_INFORMATION` con los flags delante; se resuelve en user mode |
| `FileNormalizedNameInfo` | implementada | el nombre normalizado es la ruta NT del objeto, la misma que devuelve `GetFinalPathNameByHandleW(VOLUME_NAME_NT)` |
| `FileRemoteProtocolInfo` | pendiente | necesita `FileRemoteProtocolInformation` en el kernel (Etapa 5) |
| `FileStorageInfo` | pendiente | necesita `FileStorageInformation` en el kernel (Etapa 5) |
| `FileDispositionInfoEx` | pendiente | necesita `FileDispositionInformationEx` en el kernel (Etapa 5) |
| `FileCaseSensitiveInfo` | pendiente | no existe como clase NT; es un concepto de Windows 10 |

El renombrado (en `Set` y en `Get`) comparte el helper `Nt6RenameFileByHandle()`
(`dll/win32/kernel32/kernel32_vista/fileinfo.c`), que convierte la ruta DOS a
ruta NT y reconstruye el `FILE_RENAME_INFORMATION`. Se reenvia tambien
`RootDirectory` y se valida que el nombre quepa en el bucle del llamante y que
esta terminado en null.

`FileNormalizedNameInfo` devuelve la ruta NT del objeto
(`\Device\HarddiskVolumeN\...`), que es la que produce
`GetFinalPathNameByHandleW(VOLUME_NAME_NT)` en este arbol; Windows devuelve
`\??\C:\...`. Es una diferencia de formato, no de contenido.

Los tipos `FILE_RENAME_INFORMATION_EX` y `FILE_NORMALIZED_NAME_INFORMATION` no
los declara el NDK de este arbol (que apunta a NT 5.2), asi que estan definidos
en la cabecera privada del modulo Vista.

## S3 — advapi32: conversion entre descriptor y mascara de acceso

`ConvertSecurityDescriptorToAccessA/W` y `ConvertAccessToSecurityDescriptorA/W`
eran stubs (tambien en el arbol longhorn de referencia).

- `dll/win32/advapi32/sec/convertsd.c`:
  - La conversion descriptor -> mascara recorre el DACL y suma las mascaras de
    los ACE que conceden al fiduciario indicado, restando las de los que
    deniegan. El ACE se recorre a mano porque ni el kernel ni este arbol
    implementan `GetAce`.
  - El fiduciario se resuelve con `LookupAccountNameW`.
  - La conversion mascara -> descriptor construye un descriptor con un unico
    ACE de acceso concedido, en una sola asignacion (descriptor y ACL juntos),
    conservando el propietario y el grupo del descriptor anterior.
- **Limites documentados**:
  - No se expanden los grupos a los que pertenece el fiduciario, porque
    `GetEffectiveRightsFromAcl` (que lo haria) es un stub en este arbol. El
    resultado es el acceso directo del fiduciario, sin los derechos que le
    llegan por sus grupos: **puede ser mas permisivo que el de Windows**
    (un ACE de denegar por grupo no se aplica) y **puede ser menos permisivo**
    (un ACE de conceder por grupo no se aplica). Los ACE `INHERIT_ONLY_ACE` se
    ignoran, igual que en Windows.
  - El descriptor que se devuelve es absoluto (no relativo a si mismo), con el
    propietario y el grupo copiados dentro de la misma asignacion para que no
    apunten a memoria que el llamante pueda liberar.
- Test de API: `modules/rostests/apitests/advapi32/ConvertSecurityDescriptor.c`.

## S4 — kernel32: enumeracion de recursos y temporizador

- `dll/win32/kernel32/kernel32_vista/resource.c`:
  - `EnumResourceNamesExA/W`, `EnumResourceTypesExA/W` y
    `EnumResourceLanguagesExA/W` sobre las variantes existentes, con la
    conversion a ANSI cuando el tipo de caracter lo pide.
  - `CreateWaitableTimerExA/W` sobre `CreateWaitableTimer`, con la
    validacion de las banderas de creacion.
- Test de API: `modules/rostests/apitests/kernel32/VistaResourceAndTimer.c`.
  Las APIs solo existen en el conjunto de exports NT 6.0, asi que el test las
  resuelve de forma dinamica y se salta si no estan.

## Verificacion

```sh
# el export solo existe con el conjunto de exports NT 6.0
grep SetFileInformationByHandle <build-0x600>/dll/win32/kernel32/kernel32.def
grep -c SetFileInformationByHandle <build-0x502>/dll/win32/kernel32/kernel32.def || true

# test de API (dentro del LiveCD o del regtest)
kernel32_apitest -t SetFileInformationByHandle
```

## S5 — advapi32: `ConvertSecurityDescriptorToAccessNamed*` y `GetAccessPermissionsForObject*`

Estas cuatro funciones eran stubs en `advapi32.spec` y ahora están implementadas
en `dll/win32/advapi32/sec/convertsd.c`, siguiendo el patrón de
`ConvertSecurityDescriptorToAccess*` (sección S3).

| Función | Estado | Notas |
| --- | --- | --- |
| `ConvertSecurityDescriptorToAccessNamedW` | implementado | recorre el DACL y devuelve una entrada `TRUSTEE_ACCESSW` por SID único con el acceso efectivo (`Granted & ~Denied`) |
| `ConvertSecurityDescriptorToAccessNamedA` | implementado | wrapper ANSI que convierte el nombre del objeto y delega en la variante W |
| `GetAccessPermissionsForObjectW` | implementado | delega en `ConvertSecurityDescriptorToAccessNamedW` |
| `GetAccessPermissionsForObjectA` | implementado | wrapper ANSI de `GetAccessPermissionsForObjectW` |

- `pObjectName` / `lpObjectName` se aceptan por compatibilidad con la API de
  Windows pero no se usan para resolver el descriptor: el llamante ya lo
  suministra a través de `psd`.
- `ObjectType` se acepta por compatibilidad pero no influye en el resultado.
- El resultado es el acceso directo del fiduciario, sin expandir membresías de
  grupo (misma limitación documentada en S3).
- El test de API está en `modules/rostests/apitests/advapi32/ConvertSecurityDescriptorNamed.c`.

## Verificacion

```sh
# el export solo existe con el conjunto de exports NT 6.0
grep ConvertSecurityDescriptorToAccessNamed <build-0x600>/dll/win32/advapi32/advapi32.def
grep -c ConvertSecurityDescriptorToAccessNamed <build-0x502>/dll/win32/advapi32/advapi32.def || true

# test de API (dentro del LiveCD o del regtest)
advapi32_apitest -t ConvertSecurityDescriptorNamed
```

## S6 — kernel32: `CheckForReadOnlyResource` y `WerpNotify*`

Estas cuatro funciones eran stubs en `kernel32.spec` y ahora están implementadas
en `dll/win32/kernel32/client/except.c`.

| Función | Estado | Notas |
| --- | --- | --- |
| `CheckForReadOnlyResource` | implementado | wrapper sobre `BasepCheckForReadOnlyResource`, que ya existía internamente para el manejador de excepciones de InstallShield |
| `WerpNotifyLoadStringResource` | stub funcional | no-op que retorna `ERROR_SUCCESS` (WER no está implementado) |
| `WerpNotifyLoadStringResourceEx` | stub funcional | no-op que retorna `ERROR_SUCCESS` |
| `WerpNotifyUseStringResource` | stub funcional | no-op que retorna `ERROR_SUCCESS` |

- `CheckForReadOnlyResource` expone la lógica ya usada por el manejador de
  excepciones de kernel32 (`except.c:172`): si un hilo intenta escribir en una
  página de solo lectura de una imagen que pertenece a la sección de recursos,
  la página se marca como escribible y la ejecución continúa.
- La firma es `LONG WINAPI CheckForReadOnlyResource(PVOID)`, con **un** solo
  argumento. El `.def` de ReactOS declara la aridad, así que la entrada del
  spec debe ser `CheckForReadOnlyResource(ptr)`: con `ptr long` el enlazador
  busca el símbolo decorado `CheckForReadOnlyResource@8` mientras que la
  implementación exporta `@4`, y el build 0x600 deja de enlazar. El test de
  API (`kernel32/CheckForReadOnlyResource.c:14`) también la declara con un
  único `PVOID`.
- Las funciones `WerpNotify*` son notificaciones de Windows Error Reporting.
  Como WER no está implementado en este árbol, son no-operaciones que reportan
  éxito.
- El test de API está en `modules/rostests/apitests/kernel32/CheckForReadOnlyResource.c`.

## Verificacion

```sh
# el export solo existe con el conjunto de exports NT 6.0
grep CheckForReadOnlyResource <build-0x600>/dll/win32/kernel32/kernel32.def
grep -c CheckForReadOnlyResource <build-0x502>/dll/win32/kernel32/kernel32.def || true

# el build 0x600 tiene que enlazar kernel32 (la aridad del spec importa)
ninja -C <build-0x600> dll/win32/kernel32/kernel32.dll

# test de API (dentro del LiveCD o del regtest)
kernel32_apitest -t CheckForReadOnlyResource
```

## Siguientes candidatos

- `kernel32`: las cuatro clases de `GetFileInformationByHandleEx` que quedan
  pendientes necesitan clases NT que el kernel todavia no implementa
  (Etapa 5): `FileRemoteProtocolInfo`, `FileStorageInfo`,
  `FileDispositionInfoEx` y `FileCaseSensitiveInfo`.
