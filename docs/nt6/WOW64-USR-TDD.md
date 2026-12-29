# WoW64: identificadores de GDI y USER con el bit 31

## Alcance

win32k guarda los identificadores extendidos con signo. Un HDC de 32 bits con el
bit 31 activo, como `0x8a010543`, es `0xffffffff8a010543` en el nucleo. Si el
puente lo extiende con ceros, win32k no lo encuentra.

Solo se ve con muchos objetos o varios hilos, cuando el contador de reutilizacion
de la entrada pasa de 0x7f. Mesa fallaba asi: `ChoosePixelFormat error 6` en
programas de 32 bits, una de cada pocas veces.

## RED

`tools/nt6/user/dcthreads.c`: ocho hilos piden y sueltan HDC y miran que ventana
les corresponde. En WoW64, `WindowFromDC` y `ReleaseDC` fallaban 602 veces de
1200. En 64 bits, ninguna.

## Implementacion y GREEN

`param_handle()` en `dll/win32/wow64win/user.c` extiende con signo el argumento de
las rutinas de `NtUserCallOneParam`, `NtUserCallTwoParam` y
`NtUserCallHwndParamLock` que reciben un identificador. Las demas siguen con
ceros. LiberNT tiene el mismo defecto: no esta copiado de alli.

GREEN: 16 pruebas, 0 fallos, en 64 bits y en WoW64.

## Limites

Una rutina nueva de `NtUserCall*` que reciba un identificador se tiene que anadir a
la lista. Las estructuras con identificadores usan `LongToHandle`.
