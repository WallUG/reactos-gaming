# Linea base de los apitests

Generado con el arnes de regresion sobre la imagen `build-nt6-regtest`
(ReactOS 5.2, entorno vivo del LiveCD).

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
| SetConsoleWindowInfo | 62 | 10 | 0 |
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

**Total: 6778 tests, 268 fallos, 26 saltados, 65 suites.**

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

El arnes queda documentado en `docs/nt6/REGTEST.md`.
