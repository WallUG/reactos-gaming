# Inventario NT 5.2 -> NT 6.0

Generado desde `abb6d14c4ae` (`feat/nt6-integration`).

## Resumen

| Metrica | Valor |
| --- | ---: |
| Targets CMake | 1253 |
| Targets unicos | 1239 |
| Ficheros .spec | 630 |
| Lineas de export declaradas | 38266 |
| Lineas de stub declaradas | 6714 |
| Syscalls listadas | 296 |
| Syscalls NT 5.2 | 297 |
| Syscalls NT 6.0 | 22 |
| Nodos de dependencia | 613 |
| Aristas de dependencia | 3085 |

## Componentes por categoria

| Categoria | Ficheros | Targets |
| --- | ---: | ---: |
| `base` | 3986 | 164 |
| `boot` | 342 | 2 |
| `dll` | 8548 | 409 |
| `drivers` | 2583 | 110 |
| `hal` | 147 | 2 |
| `modules` | 4004 | 359 |
| `ntoskrnl` | 491 | 4 |
| `sdk` | 6444 | 127 |
| `subsystems` | 257 | 9 |
| `win32ss` | 2329 | 62 |

## Syscalls NT 6.0

La tabla `sysfuncs.h` contiene 297 syscalls NT 5.2 y 22 adiciones NT 6.0.
`sysfuncs.lst` lista 296 entradas.

Entradas presentes en `sysfuncs.h` pero ausentes de `sysfuncs.lst`:

- `NtDrawText`

## Dependencias

Top consumidores (out-degree):

| Componente | Dependencias |
| --- | ---: |
| `msi` | 21 |
| `mfmp4srcsnk` | 16 |
| `mfsrcsnk` | 16 |
| `quartz` | 15 |
| `shellbtrfs` | 15 |
| `mfreadwrite` | 15 |
| `windowscodecs` | 15 |
| `winedmo` | 15 |
| `desk` | 14 |
| `sysdm` | 14 |
| `dwrite` | 14 |
| `stobject` | 14 |
| `browseui` | 14 |
| `devmgr` | 14 |
| `mfplat` | 14 |

Top dependencias (in-degree):

| Componente | Consumidores |
| --- | ---: |
| `kernel32` | 442 |
| `ntdll` | 427 |
| `msvcrt` | 405 |
| `user32` | 211 |
| `advapi32` | 195 |
| `ntoskrnl` | 137 |
| `ole32` | 123 |
| `hal` | 121 |
| `gdi32` | 102 |
| `kernel32_vista` | 70 |
| `comctl32` | 61 |
| `oleaut32` | 61 |
| `shlwapi` | 53 |
| `shell32` | 44 |
| `rpcrt4` | 37 |

## Hotspots ABI

| Contrato | Ficheros | Ocurrencias |
| --- | ---: | ---: |
| `EPROCESS` | 37 | 63 |
| `ETHREAD` | 25 | 44 |
| `KPROCESS` | 11 | 52 |
| `KTHREAD` | 32 | 1349 |
| `KUSER_SHARED_DATA` | 26 | 858 |
| `OBJECT_TYPE_INITIALIZER` | 22 | 32 |
| `PEB` | 26 | 102 |
| `TEB` | 40 | 545 |
| `IRP` | 249 | 1384 |
| `KAPC` | 24 | 68 |
| `KDPC` | 58 | 99 |

Los recuentos de exports y stubs cuentan lineas de `.spec` declaradas, no la tabla de exports final.
## Top .spec

| Fichero | Exports | Stubs |
| --- | ---: | ---: |
| `dll/win32/ucrtbase/ucrtbase.spec` | 2236 | 95 |
| `ntoskrnl/ntoskrnl.spec` | 1464 | 0 |
| `dll/win32/kernelbase/wine/kernelbase.spec` | 1389 | 71 |
| `dll/ntdll/def/ntdll.spec` | 1277 | 0 |
| `dll/win32/msvcrt40/msvcrt40.spec` | 1010 | 449 |
| `dll/win32/msvcrt20/msvcrt20.spec` | 1006 | 441 |
| `dll/win32/kernel32/kernel32.spec` | 939 | 0 |
| `modules/rostests/apitests/win32u/win32u_vista/win32u_vista.spec` | 771 | 0 |
| `win32ss/user/user32/user32.spec` | 726 | 0 |
| `modules/rostests/apitests/win32u/win32u_xpsp2/win32u_xpsp2.spec` | 667 | 0 |
| `modules/rostests/apitests/win32u/win32u_2k3sp2/win32u_2k3sp2.spec` | 666 | 0 |
| `win32ss/win32u/win32u.spec` | 661 | 0 |
| `dll/win32/advapi32/advapi32.spec` | 653 | 116 |
| `dll/win32/msvcrt/msvcrt.spec` | 644 | 13 |
| `dll/win32/setupapi/setupapi.spec` | 584 | 76 |

