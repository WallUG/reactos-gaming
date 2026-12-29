# Matematicas de ucrtbase y fmod

## Alcance

Las funciones de C99 que los programas de Visual Studio 2015 en adelante, y
nuestra Mesa, toman de `ucrtbase.dll`, y `fmod` de `msvcrt.dll` en amd64.

Prueba: `tools/nt6/runtime/ucrtmath.c`.

## RED

| | amd64 | 32 bits |
|---|---|---|
| Fallos de unas 510 pruebas | 209 | 212 |

- Unas ciento cincuenta exportaciones eran esqueletos: `lround`, `trunc`,
  `rint`, `fmax`, `cbrt`, `erf`, `fesetround`, `cexp`...
- En amd64 `fmod` y `fmodf` daban siempre NaN, tambien en `msvcrt.dll`: las
  mascaras del estado del x87 salian al reves del conversor de ensamblador.
- La vista inicial de OpenGL media 0x0 en amd64: Mesa redondea con `lroundf`.

## Implementacion y GREEN

- `dll/win32/ucrtbase/math` con las fuentes de LiberNT. No van en `crtmath`,
  que tambien es parte de `msvcrt.dll` y del nucleo.
- `tgamma`, `lgamma`, `nan` y `_handle_error` son propias: LiberNT no tiene las
  tres primeras. Error maximo de las gammas: 1,5e-15.
- 589 pruebas, 0 fallos en amd64; 555 y 0 en WoW64 y en i386.

## Limites

- `_get_FMA3_enable` y `_set_SSE2_enable` devuelven 0: no hay versiones con
  FMA3 ni con SSE2 de las funciones trascendentes.
- Siguen sin hacer `_dexp`, `_dsin` y el resto de ayudas internas de C++ de
  Microsoft, que casi nadie importa.
