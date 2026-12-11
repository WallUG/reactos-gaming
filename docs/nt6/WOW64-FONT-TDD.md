# Evidencia TDD de fuentes y enumeración GDI

## Alcance

Se trabajaron `NtGdiAddFontResourceW`, `NtGdiEnumObjects`, `NtGdiGetETM`,
`NtGdiGetFontFileData`, `NtGdiGetFontFileInfo`,
`NtGdiGetFontRealizationInfo` y `NtGdiGetRealizationInfo`.

`EnumFonts` no es una syscall en este árbol: `EnumFontsA/W` delega en
`EnumFontFamiliesA/W`, cuya ruta ya funcionaba. No se añadió un thunk ficticio.
`EnumObjects`, `GetETM`, `GetFontFileData`, `GetFontFileInfo` y
`GetFontRealizationInfo` siguen siendo stubs nativos: sus thunks conservan el
resultado, pero no inventan funcionalidad.

## RED

Commit del banco: `3a80e6aca4b` (`[NT6] Tools: agregar la prueba wow64font`).
Evidencia: `/tmp/opencode/wow64-font-red-final/`.

- amd64: un fallo, `RemoveFontResourceExW(FR_PRIVATE)`. Añadir Arial funciona y
  `GdiRealizationInfo` devuelve tecnología 3.
- i386: siete fallos, uno por cada servicio pendiente. Los logs muestran
  `no 32-bit thunk` y retornos `0x80000100`, no resultados GDI válidos.
- `EnumFontsA` ya enumera 32 fuentes en ambos modos.

El fallo de borrado no era WoW64: el servicio nativo buscaba las fuentes privadas
en `g_FontListHead` en vez de `PrivateFontListHead`.

## Implementación y GREEN

Commit: `46441a7e1a8` (`[NT6] wow64win: completar los servicios GDI de fuentes`).

- Siete thunks nuevos; `wow64win` pasa a 505 (397 generados y 108 manuales) y el
  informe queda en 236 exclusiones.
- `LOGBRUSH` convierte el hatch nativo a 32 bits con límite de entradas.
- `GetFontFileInfo` convierte `PSIZE_T` solo cuando el servicio tiene éxito; los
  fallos nativos dejan intacto el valor del invitado.
- Los demás layouts son planos y se llaman directamente, como en LiberNT.
- La eliminación de fuentes desenlaza entradas antes de liberarlas, distingue la
  lista privada de la global y limpia fuera de los bloqueos. Se adaptó la
  deduplicación a nuestro `FONTGDI`, sin añadir `IsVertical` ni
  `g_FontMatchCount`, que no existen en este backend.

Construcción ejecutada:

```sh
ninja -C /home/demox/build-nt6-amd64 -j2 wow64win win32k
ninja -C /home/demox/build-nt6-i386-check -j2 win32k gdi32
python3 -I tools/nt6/gen_wow64win.py --check
ninja -C /home/demox/build-nt6-amd64 -j2 bootcd
```

Los ejecutables se compilaron con:

```sh
/home/demox/RosBE/i386/bin/i686-w64-mingw32-gcc -O1 \
  -o /tmp/opencode/wow64font.exe tools/nt6/wow64/wow64font.c -lgdi32 -luser32
/home/demox/RosBE/amd64/bin/x86_64-w64-mingw32-gcc -O1 \
  -o /tmp/opencode/font64.exe tools/nt6/wow64/wow64font.c -lgdi32 -luser32
```

GREEN: `/tmp/opencode/wow64-font-green/`.

- `font64.exe` y `wow64font.exe`: **0 fallos**.
- Alta y borrado de `arial.ttf` con `FR_PRIVATE`: correctos en ambos.
- `GdiRealizationInfo`: tecnología 3 en ambos.
- `EnumFontsA`: 32 fuentes en ambos.
- Los cinco stubs devuelven exactamente lo mismo que en nativo, y el tamaño de
  `GetFontFileInfo` queda intacto al fallar.
- `wow64gdi`, `wow64ime` y `wow64ui`: 0 fallos; `wow64msg`: `timer=48` y
  `destroyed=1`. Notepad amd64 sigue abierto en `07-after.png`.
- No hay `Fatal System Error`, bugcheck ni mensajes `no 32-bit thunk`.

## Cobertura y límites

| Ruta | Resultado validado |
|---|---|
| `AddFontResourceW` | Alta privada real y borrado posterior |
| `GetRealizationInfo` | Éxito real y tecnología escalable |
| `EnumObjects` | El stub nativo devuelve cero |
| `GetETM` | El stub nativo devuelve FALSE |
| `GetFontFileData` | El stub nativo devuelve cero |
| `GetFontFileInfo` | El stub nativo devuelve cero y no altera el tamaño |
| `GetFontRealizationInfo` | El stub nativo devuelve FALSE |
| `EnumFontsA` | La ruta existente enumera fuentes sin thunk nuevo |

No se afirma cobertura de éxito para los cinco stubs ni para la conversión real de
`LOGBRUSH`/`PSIZE_T`, porque el backend actual no produce esos resultados. Tampoco
se probaron colecciones, archivos PFM/PFB, fuentes de terceros ni concurrencia de
carga/descarga. No se mide porcentaje de líneas con este banco.
