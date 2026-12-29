# Proteccion de las vistas de seccion

## Alcance

`VirtualProtect`, `VirtualQuery` y `VirtualAlloc(MEM_COMMIT)` sobre memoria
compartida y ficheros proyectados, en `ntoskrnl/mm/ARM3` y `mm/section.c`.

Prueba: `tools/nt6/mm/viewprot.c`.

## RED

71 fallos de 147 en amd64 y WoW64: el cambio de proteccion no llegaba a las
paginas sin tocar, `PAGE_GUARD` no saltaba, `VirtualQuery` devolvia la
proteccion de la vista entera y se aceptaban protecciones que la seccion no
permite.

## Implementacion y GREEN

- Una pagina sin tocar con proteccion propia lleva un PTE con `Prototype` y
  `PageFileHigh == MI_PTE_LOOKUP_NEEDED`; un PTE vacio tiene la del VAD.
- `MiProtectMappedView` cambia los PTE con un solo vaciado de la TLB.
- `VirtualProtect` comprueba que la proteccion cabe en la de la seccion.
- 156 pruebas, 0 fallos en amd64, WoW64 e i386. Wine kernel32 virtual baja de
  5503 a 939 fallos.
- Cambiar 256 paginas compartidas: de 7 ms a 48 us en amd64, y de 8 ms a 24 us
  en i386 con varias CPU (con el vaciado de la TLB por proceso).

## Limites

- En las imagenes, `VirtualProtect` devuelve `READWRITE` donde Vista dice
  `WRITECOPY`.
- `NtCreateSection` acepta combinaciones de atributos que Vista rechaza.
