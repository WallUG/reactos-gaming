# Linea base de los apitests

Generado con el arnes de regresion sobre las suites de kernel32 y advapi32
(67 tests, uno por invocacion).

| Entorno | Suites | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: | ---: |
| LiveCD 0x502 (5.2) | 65 | 6778 | 258 | 26 |
| LiveCD 0x502-nt6 (6.0) | 65 | 6909 | 258 | 26 |
| **Instalado 0x502 (5.2)** | 63 | 6958 | 28 | 14 |

La diferencia entre el LiveCD y el sistema instalado (258 frente a 28 fallos)
es el precio del entorno: en el LiveCD el ejecutable de los tests esta en el
CD, la sesion es la del "Default User" y no hay firmware real.

## Sistema instalado (la linea base real)

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| FindActCtxSectionStringW | 176 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| FindFiles | 367 | 4 | 0 |
| LockServiceDatabase | 114 | 4 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 15 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 48 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| EnumSystemCodePages | 512 | 0 | 0 |
| FLS | 120 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetComputerNameEx | 365 | 0 | 0 |
| GetCurrentDirectory | 32 | 0 | 0 |
| GetDriveType | 15 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetFinalPathNameByHandle | 67 | 0 | 1 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 8 | 0 | 0 |
| GetVolumeInformation | 21 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| Hash | 42 | 0 | 0 |
| InitOnce | 0 | 0 | 3 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 21 | 0 | 0 |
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
| SetComputerNameExW | 1228 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetCurrentDirectory | 28 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 1 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 0 | 0 | 1 |
| WideCharToMultiByte | 477 | 0 | 0 |
| WriteFile | 44 | 0 | 0 |
| dosdev | 146 | 0 | 0 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

Los 28 fallos que quedan:

- `SystemFirmware` (10): el firmware que expone QEMU.
- `FindActCtxSectionStringW` (10): el contexto de activacion por defecto usa el
  manifiesto de los common-controls **5.82** (el de upstream), que tiene 28
  clases y ninguna versionada; Windows tiene 27. Ademas, el handle que
  devuelve la consulta es el contexto en el que se encontro la seccion, y no
  el contexto activo del llamante.
- `LockServiceDatabase` (4): el SCM no informa de quien tiene el bloqueo de
  la base de datos (el resto de la suite ya pasa).
- `FindFiles` (4): el error de una ruta invalida es ERROR_PATH_NOT_FOUND en
  vez de ERROR_INVALID_NAME.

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

## Lo que el arnes ha encontrado

- `LookupAccountNameW` se colgaba con un `ReferencedDomainName` NULL;
- `EnumResourceLanguagesW` no admitia un nombre NULL (y `EnumResourceLanguagesExW`
  dependia de ello);
- `WideCharToMultiByte` no soportaba `WC_ERR_INVALID_CHARS` ni el
  comportamiento de Vista con los surrogates sueltos;
- el PEB guardaba los callbacks del FLS con el layout de XP en vez del de
  Vista;
- `EnumSystemCodePages` enumeraba los nombres de los code pages en vez de
  sus numeros, y rechazaba los flags 0;
- el runtime RPC no limpiaba el ultimo error cuando la llamada tinha exito;
- `GetDriveType` no resolvia el tipo de las unidades substituidas;
- los IOCTL de mountdev del partmgr no trataban bien el buffer insuficiente;
- `MD5Final` y `MD4Final` no actualizaban el contador de bits del contexto;
- la seccion de informacion de ensamblados del contexto de activacion no
  estaba implementada, y las consultas devolvian el contexto equivocado;
- el OOBE mostraba dialogos modales en un setup desatendido;
- el shell solo procesaba la clave `RunOnce` en el primer inicio de sesion,
  asi que el `RunOnce` del OOBE no se ejecutaba nunca;
- el test de `LoadLibraryExW` llamaba a un puntero nulo y tumbaba el proceso
  entero, con lo que se perdian las suites siguientes;
- los DLL y los manifiestos de las pruebas de activacion de contextos no
  llegaban al sistema instalado con el nombre correcto.

El arnes queda documentado en `docs/nt6/REGTEST.md`.
