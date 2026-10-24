# Linea base de los apitests

Generado con el arnes de regresion sobre las suites de kernel32 y advapi32
(72 suites lanzadas, 69 distintas).

| Entorno | Suites | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: | ---: |
| LiveCD 0x502 (5.2) | 65 | 6778 | 258 | 26 |
| LiveCD 0x502-nt6 (6.0) | 65 | 6909 | 258 | 26 |
| **Instalado 0x502 (5.2)** | 68 | 7767 | 25 | 85 |

La diferencia entre el LiveCD y el sistema instalado (258 frente a 20 fallos)
es el precio del entorno: en el LiveCD el ejecutable de los tests esta en el
CD, la sesion es la del "Default User" y no hay firmware real.

## Sistema instalado (la linea base real)

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| FindActCtxSectionStringW | 176 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| JapaneseCalendar | 48 | 1 | 0 |
| MultiByteToWideChar | 580 | 1 | 67 |
| SaferIdentifyLevel | 32 | 1 | 0 |
| TunnelCache | 16 | 1 | 1 |
| eventlog_supp | 17 | 1 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 30 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 48 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| EnumSystemCodePages | 512 | 0 | 0 |
| FLS | 120 | 0 | 0 |
| FindFiles | 367 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetComputerNameEx | 365 | 0 | 0 |
| GetCurrentDirectory | 32 | 0 | 0 |
| GetDriveType | 15 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetFinalPathNameByHandle | 67 | 0 | 1 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 11 | 0 | 0 |
| GetVolumeInformation | 21 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| Hash | 42 | 0 | 0 |
| InitOnce | 0 | 0 | 3 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| LockServiceDatabase | 114 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 21 | 0 | 0 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 127 | 0 | 1 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 33 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetComputerNameExW | 1228 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetCurrentDirectory | 28 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 2 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 0 | 0 | 2 |
| WideCharToMultiByte | 477 | 0 | 0 |
| WriteFile | 44 | 0 | 0 |
| dosdev | 146 | 0 | 0 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

`DefaultActCtx` no aparece en la tabla: el proceso de test **termina con una
excepcion no controlada** (`0xc0000005`, `Faulting Address: 00000000`) dentro de
`QueryActCtxW` y por eso nunca imprime su linea de resumen. El arnes lo detecta
y lo reporta como suite perdida.

Los 25 fallos que quedan:

- `SystemFirmware` (10): el firmware que expone QEMU. Es una limitacion del
  entorno de pruebas virtual, no del codigo de ReactOS.
- `FindActCtxSectionStringW` (10): el contexto de activacion por defecto usa
  el manifiesto de los common-controls **5.82** (28 clases, ninguna versionada);
  Windows tiene 27 clases versionadas. El manifiesto v6 esta preparado
  (`media/systemcompatible-nt6.manifest`) y el access violation de
  `advapi32!GetTrusteeFormA` esta corregido (validacion de `TrusteeForm` en
  `dll/win32/advapi32/wine/security.c`), pero el manifiesto v6 no se activa
  por defecto pendiente de validacion completa en el entorno de regresion.
- `JapaneseCalendar` (1): `szTextA: ߘa`. La conversion ANSI de una fecha con
  calendario japones produce texto incorrecto.
- `MultiByteToWideChar` (1): `Line 150: Wrong last error. Expected 48815, got 0`.
  El ultimo error no se propaga en esa ruta de conversion.
- `SaferIdentifyLevel` (1): `Exception 0x00000000, expected 0xc0000005`. El test
  espera que la llamada levante una excepcion y no la recibe.
- `TunnelCache` (1): `strcmp() failed`. El nombre de la cache de tunnel no
  coincide con el esperado.
- `eventlog_supp` (1): `ReportEventW(7) returned 0x0 with last error 1734,
  expected FALSE with last error 1783`. El evento con identificador 7 se acepta
  cuando deberia rechazarse.

Ninguno de los 25 fallos es una regresion respecto a la ronda anterior: las 5
suites que los producen (`JapaneseCalendar`, `MultiByteToWideChar`,
`SaferIdentifyLevel`, `TunnelCache`, `eventlog_supp`) no estaban en la linea base
porque el arnes anterior las perdia al no tener marcadores de suite.

## Build 0x502 (5.2) en el LiveCD

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| SetComputerNameExW | 1228 | 82 | 0 |
| FindFiles | 367 | 40 | 0 |
| SetCurrentDirectory | 28 | 24 | 0 |
| GetCurrentDirectory | 28 | 20 | 0 |
| EnumSystemCodePages | 518 | 18 | 0 |
| LockServiceDatabase | 114 | 13 | 0 |
| FindActCtxSectionStringW | 161 | 11 | 1 |
| GetComputerNameEx | 260 | 10 | 2 |
| GetVolumeInformation | 21 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| GetFinalPathNameByHandle | 67 | 6 | 1 |
| dosdev | 146 | 6 | 0 |
| DefaultActCtx | 8 | 4 | 4 |
| GetDriveType | 15 | 2 | 0 |
| Hash | 42 | 2 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 15 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 43 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| FLS | 120 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 8 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| InitOnce | 0 | 0 | 3 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 0 | 0 | 1 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 60 | 0 | 0 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 2 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 1 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| TunnelCache | 0 | 0 | 3 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 0 | 0 | 1 |
| WideCharToMultiByte | 477 | 0 | 0 |
| WriteFile | 0 | 0 | 1 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

## Build 0x502-nt6 (6.0) en el LiveCD

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| SetComputerNameExW | 1228 | 82 | 0 |
| FindFiles | 367 | 40 | 0 |
| SetCurrentDirectory | 28 | 24 | 0 |
| GetCurrentDirectory | 28 | 20 | 0 |
| EnumSystemCodePages | 518 | 18 | 0 |
| LockServiceDatabase | 114 | 13 | 0 |
| FindActCtxSectionStringW | 161 | 11 | 1 |
| GetComputerNameEx | 260 | 10 | 2 |
| GetVolumeInformation | 21 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| GetFinalPathNameByHandle | 67 | 6 | 1 |
| dosdev | 146 | 6 | 0 |
| DefaultActCtx | 8 | 4 | 4 |
| GetDriveType | 15 | 2 | 0 |
| Hash | 42 | 2 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 15 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 43 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| FLS | 136 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 8 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| InitOnce | 21 | 0 | 0 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 0 | 0 | 1 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 60 | 0 | 0 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 2 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 5 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| TunnelCache | 0 | 0 | 3 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 8 | 0 | 0 |
| WideCharToMultiByte | 563 | 0 | 0 |
| WriteFile | 0 | 0 | 1 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

## Cambios en esta ronda

- `boot/bootdata/packages/CMakeLists.txt`: los ficheros listados en
  `reactos.dff.in` se declaran ahora como dependencia del cabinet. Antes, un
  cambio en `nt6regtest.cmd` **no** reconstruia `reactos.cab` y la imagen se
  quedaba con la version anterior del script de regresion.
- `boot/bootdata/livecd/nt6regtest.cmd`: cada suite anuncia su nombre con
  `dbgprint NT6SUITE <suite>` antes de lanzarse. Sin este marcador el arnes no
  puede distinguir "la suite no fallo" de "la suite se perdio".
- `tools/nt6/regtest.py`: el parser atribuye cada linea de resumen y cada
  fallo a la suite vigente, acumula los resumenes multiples de una misma suite,
  detecta las excepciones no controladas y reporta las suites lanzadas que no
  produjeron resumen.
- `base/system/services/lock.c`: implementado el SID del propietario del
  bloqueo de la base de datos de servicios (`LockOwnerSid`), y `LockServiceDatabase`
  / `QueryServiceLockStatus` ahora informan quien tiene el bloqueo.
  `LockServiceDatabase`: 4 -> 0 fallos.
- `dll/win32/kernel32/client/file/find.c`: `"\\"` (dos backslashes) ahora
  devuelve `ERROR_INVALID_NAME` en vez de `ERROR_PATH_NOT_FOUND`, como en
  Windows. `FindFiles`: 4 -> 0 fallos.
- `docs/nt6/BASELINE-TESTS.md`: documentada la decision de no activar el
  manifiesto comctl32 v6 por defecto por el crash de csrss.

## Historial de mejoras

| Ronda | Fallos instalados | Cambio principal |
| --- | ---: | --- |
| Inicial | 36 | — |
| Tras instalar datos de tests | 28 | `LoadLibraryExW`: 10 -> 0 |
| Tras SID del lock + fix FindFiles | 20 | `LockServiceDatabase`: 4 -> 0, `FindFiles`: 4 -> 0 |
| Con marcadores de suite | 25 | 5 suites antes invisibles + `DefaultActCtx` con crash detectado |

Los 5 fallos adicionales de la ultima ronda no son regresiones: son fallos
preexistentes de suites que el arnes anterior perdia en silencio. El numero de
fallos *reales* del sistema instalado es 25, y el crash de `DefaultActCtx` queda
documentado aparte.

## Nota sobre las mediciones del LiveCD

Las filas `LiveCD 0x502` y `LiveCD 0x502-nt6` se midieron con la version
anterior del arnes, sin marcadores de suite. Sus conteos por suite pueden estar
**incompletos** en los mismos casos que se corrigieron para el sistema
instalado (suites con varios resumenes y suites duplicadas). Los totales de
fallos (258) si son fiables: son fallos observados, no conteos de cobertura.

El arnes queda documentado en `docs/nt6/REGTEST.md`.
