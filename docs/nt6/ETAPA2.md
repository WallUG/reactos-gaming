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

## Verificacion

```sh
# el export solo existe con el conjunto de exports NT 6.0
grep SetFileInformationByHandle <build-0x600>/dll/win32/kernel32/kernel32.def
grep -c SetFileInformationByHandle <build-0x502>/dll/win32/kernel32/kernel32.def || true

# test de API (dentro del LiveCD o del regtest)
kernel32_apitest -t SetFileInformationByHandle
```

## Siguientes candidatos

- `advapi32`: `ConvertSecurityDescriptorToAccessW` y
  `ConvertAccessToSecurityDescriptorW` (hoy stubs): conversion entre
  descriptores de seguridad y mascaras de acceso, que usan los instaladores y
  los servicios para comprobar permisos sin abrir el objeto.
- `kernel32`: la familia `EnumResource*Ex` (hoy stubs) y
  `CreateWaitableTimerEx`.
- `kernel32`: `GetFileInformationByHandleEx` sigue devolviendo
  `ERROR_CALL_NOT_IMPLEMENTED` para `FileRemoteProtocolInfo`,
  `FileStorageInfo`, `FileDispositionInfoEx`, `FileRenameInfoEx`,
  `FileCaseSensitiveInfo` y `FileNormalizedNameInfo`.
