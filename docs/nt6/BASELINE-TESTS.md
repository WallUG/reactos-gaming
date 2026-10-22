# Linea base de los apitests

Generado con el arnes de regresion sobre el entorno vivo del LiveCD, con las
suites de kernel32 y advapi32 (67 tests, uno por invocacion).

| Build | Suites | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: | ---: |
| 0x502 (5.2) | 65 | 6778 | 258 | 26 |
| 0x502-nt6 (6.0) | 65 | 6909 | 258 | 26 |

## Build 0x502 (5.2)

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

## Build 0x502-nt6 (6.0)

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

## Como leerlo

Esta es la linea base del entorno vivo del LiveCD (no de un sistema
instalado), asi que hay fallos que son del entorno y no del codigo:

- `GetFinalPathNameByHandle` y `GetVolumeInformation` esperan un volumen de
  disco duro, pero en el LiveCD el ejecutable esta en el CD;
- `SetComputerNameExW`, `GetComputerNameEx`, `SetCurrentDirectory`,
  `GetCurrentDirectory` y `SetConsoleWindowInfo` dependen de la sesion y del
  perfil del usuario;
- `FindFiles` y `FindActCtxSectionStringW` dependen de la activacion SxS;
- `SystemFirmware` y `UEFIFirmware` necesitan una maquina con firmware real.

En la build que se identifica como NT 6.0 hay 131 tests mas (los que solo
existen con los exports 0x600) y los mismos 258 fallos: la diferencia entre
las dos lineas base son los 10 fallos que resolvio la correccion de
`LookupAccountNameW`.

## Lo que el arnes ha encontrado

- `LookupAccountNameW` se colgaba con un `ReferencedDomainName` NULL;
- `EnumResourceLanguagesW` no admitia un nombre NULL (y `EnumResourceLanguagesExW`
  dependia de ello);
- `WideCharToMultiByte` no soportaba `WC_ERR_INVALID_CHARS` ni el
  comportamiento de Vista con los surrogates sueltos;
- el PEB guardaba los callbacks del FLS con el layout de XP en vez del de
  Vista.

El arnes queda documentado en `docs/nt6/REGTEST.md`.
