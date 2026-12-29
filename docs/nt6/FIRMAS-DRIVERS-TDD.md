# Firmas de los drivers

## Alcance

El nucleo mira quien firma cada driver al cargarlo. Opcion `NT6_DRIVER_SIGNING`: ON en
amd64 y OFF en i386. Para compilar con ella hace falta Python 3.

Un driver se acepta si se cumple una de estas cosas:

1. Es de esta misma compilacion. El nucleo lleva un catalogo con sus resumenes.
2. Lleva una firma de Microsoft. La del programa de hardware (WHQL) es una de ellas.
3. Esta en un catalogo firmado por Microsoft de `System32\CatRoot`.

Que pasa con los demas lo decide el valor DWORD `DriverSignaturePolicy` de
`HKLM\SYSTEM\CurrentControlSet\Control\CI`:

| Valor | Efecto |
| --- | --- |
| 0 | no se mira nada |
| 1 | se carga y el registro de depuracion lo dice. Es el valor por defecto |
| 2 | no se carga: `STATUS_INVALID_IMAGE_HASH` |

## RED

`tools/nt6/security/drvsig.c`, 225 comprobaciones. Antes no existian ni la politica ni la
clase 103 de `NtQuerySystemInformation`.

## Implementacion y GREEN

- `sdk/lib/ci`: comprobacion de firmas y catalogos, de LiberNT, con el Mbed TLS 2.16 de
  este arbol.
- `sdk/cmake/ci.cmake`: el catalogo de los drivers y teclados que se instalan.
- `ntoskrnl/se/codeint.c`: la politica y un hilo que verifica. Con el valor 1 nadie lo
  espera.
- `devmgr`: los detalles del driver dicen quien lo firma.
- `setupapi`: el catalogo de un INF se instala y se quita con el
  (`tools/nt6/security/oemcat.c`, 28 pruebas, 0 fallos en amd64 y WoW64).

| Sistema | drvsig |
| --- | --- |
| amd64 y WoW64, LiveCD, SMP 2 | 225 pruebas, 0 fallos |
| amd64 instalado | 225 pruebas, 0 fallos |
| i386 con la opcion ON, SMP 2 | 225 pruebas, 0 fallos |

Con la politica 2 y drivers de Windows 11: `usbhub`, `ndis` y `tcpip` se aceptan por su
firma; `beep` y uno de Apple solo cuando su catalogo esta en CatRoot; uno de FTDI con
firma antigua del fabricante se rechaza.

LiberNT usa su catalogo para la politica de cada proceso y no mira los drivers.

## Limites

- Los drivers que carga freeldr al arrancar no se comprueban.
- No valen las firmas de fabricante sin Microsoft. `nvlddmkm.sys` 365.19 lleva la de
  NVIDIA: con la politica 2 depende de su catalogo, y eso no se ha probado.
- Cada driver que no es propio ni lleva firma lee todos los catalogos de CatRoot.
- El codigo 52 en el administrador de dispositivos no se ha probado con un dispositivo.
- En i386 no se ha medido cuanta pila queda libre al verificar.
- Con la opcion ON, cambiar un driver vuelve a enlazar el nucleo.
- `setupapi` no comprueba la firma al instalar.
