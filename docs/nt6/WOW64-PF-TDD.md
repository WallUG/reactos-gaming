# Evidencia TDD de NtGdiDescribePixelFormat

## Alcance

`NtGdiDescribePixelFormat` es el unico servicio trabajado en esta tanda. Su
estructura, `PIXELFORMATDESCRIPTOR`, es plana: el kernel la escribe directamente
en el buffer del llamante y no contiene punteros ni campos de tamano distinto.
El thunk solo ensancha el HDC, los dos enteros y el puntero.

## RED

Commit del banco: `c661fd4beba` (`[NT6] Tools: agregar la prueba wow64pf`).
Evidencia: `/tmp/opencode/wow64-pf-red/`.

- amd64: 0 fallos. Es la referencia nativa.
- i386: 5 fallos. Todas las llamadas devolvian `0x80000100`, el NTSTATUS de
  servicio sin thunk, tambien donde el nativo devuelve 0. El log confirma la
  ausencia del thunk para `NtGdiDescribePixelFormat`.

En QEMU el driver de display no anuncia ningun formato de pixel (maximo 0), asi
que el RED compara el resultado cero compartido, no una converscion positiva.

## Implementacion y GREEN

Commit: `0c101cdca8e` (`[NT6] wow64win: completar NtGdiDescribePixelFormat`).

- Thunk manual en `dll/win32/wow64win/gdi.c`; `wow64win` pasa a 506 thunks y el
  informe queda en 235 exclusiones.
- `C_ASSERT(sizeof(PIXELFORMATDESCRIPTOR) == 40)`, igual en i386 y amd64.
- Se conserva el resultado del servicio nativo, incluido su rechazo de
  `ppfd == NULL` con `cjpfd != 0` y el de un HDC invalido.

GREEN: `/tmp/opencode/wow64-pf-green/`.

- `pf64.exe` y `wow64pf.exe`: **0 fallos**.
- La consulta de maximo formato, el HDC invalido, el formato 1 sin formatos y el
  buffer NULL coinciden con nativo.
- `wow64font`, `wow64gdi`, `wow64ime` y `wow64ui`: 0 fallos; `wow64msg`:
  `timer=48` y `destroyed=1`. Notepad amd64 sigue abierto en `07-after.png`.
- Sin `Fatal System Error`, bugcheck ni mensajes `no 32-bit thunk`.

## Limites

- El display de QEMU no produce ningun `PIXELFORMATDESCRIPTOR` valido (maximo 0).
  La copia de los 40 bytes y la conversion de un descriptor real no estan
  ejercitadas; solo el resultado cero compartido.
- No se probo con el miniport NVIDIA, donde `DrvDescribePixelFormat` si devuelve
  formatos. Esa validacion pertenece al entorno i386 con hardware real.
- No se mide porcentaje de cobertura de lineas con este banco.
