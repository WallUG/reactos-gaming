# AVX, SSE y x87 en los contextos

## Alcance

Que los registros de coma flotante de un programa sobrevivan a una excepcion que su
manejador resuelve, y que otro hilo pueda leerlos y cambiarlos. amd64 y WoW64.

## RED

`tools/nt6/avx/avx.c`, en QEMU con `--cpu host`:

| Sistema | Antes | Despues |
| --- | --- | --- |
| amd64 | 17 pruebas, 7 fallos | 31 pruebas, 0 fallos |
| WoW64 | 17 pruebas, 9 fallos | 31 pruebas, 0 fallos |

Las 14 que faltan antes necesitan funciones de `kernel32` que no existian.

Lo que se perdia: la mitad alta de los YMM, siempre; en WoW64, tambien los XMM. El
contexto daba a cero el estado x87 y MXCSR, y lo que cambiaba el manejador en ellos no
se aplicaba.

## Implementacion y GREEN

- Nucleo, como LiberNT: `CONTEXT_EX` y el estado extendido van tras el `CONTEXT` al
  entregar una excepcion. Lo leen `NtContinue`, `NtRaiseException`,
  `NtGetContextThread` y `NtSetContextThread`.
- El registro de la excepcion esta ahora en `0x4F0` de la pila de
  `KiUserExceptionDispatcher`, como en Windows. **`ntoskrnl` y `ntdll` tienen que ser
  de la misma compilacion.**
- WoW64, que LiberNT no resuelve: `wow64cpu` carga los registros SSE y x87 del
  contexto al volver a 32 bits si alguien los cambio (`RESET_FLOATING`).
- MXCSR se limpia de bits reservados: antes hacian fallar `LDMXCSR` en el nucleo.
- `kernel32`: `GetEnabledXStateFeatures`, `InitializeContext`, `CopyContext`,
  `LocateXStateFeature`, `GetXStateFeaturesMask`, `SetXStateFeaturesMask`.

## Limites

- i386 nativo no enciende XSAVE: ningun programa ve AVX, como hasta ahora.
- No se ha probado AVX-512 ni un procesador con el formato compactado (XSAVEC).
- Las APC de usuario no llevan el estado extendido. Solo se entregan al volver de una
  llamada al sistema, donde esos registros no se conservan.
