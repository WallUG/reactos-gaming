# Tablas de paginas vacias

## Alcance

El gestor de memoria cuenta las entradas usadas de cada tabla de paginas y
suelta la tabla con la ultima. Una tabla que se queda en cero sin soltarse no
la libera nadie, y el nucleo de depuracion se para despues, lejos de la causa.

Pruebas: `tools/nt6/mm/pdecount.c` y `tools/nt6/mm/locktable.c`.

## RED

| Ruta | Donde se paraba | Lo provocaba |
|---|---|---|
| `MiProtectMappedView` | `i386/page.c`, `MiIsPageTablePresent` | Chrome al abrir una pagina |
| `MiUnmapLockedPagesInUserSpace` | `procsup.c`, al terminar el proceso | un juego de Direct3D 11 al cerrar |
| `MiIsEntireRangeCommitted` (amd64) | `virtual.c`, `MiMakeSystemAddressValid` | `VirtualProtect` en 512 GB sin tocar |

La segunda parecia al azar: si otra memoria usaba despues la misma zona, su
ultima pagina soltaba la tabla olvidada. `locktable` llena la memoria baja y
deja un solo hueco para las superficies, y falla siempre.

## Implementacion y GREEN

- `MiProtectMappedView` crea la tabla solo cuando va a escribir entradas.
- `MiIsPteOnPdeBoundary` no ponia parentesis a su argumento, y con
  `PointerPte + 1` sumaba un byte. Corregida como en LiberNT en i386, amd64 y
  arm, junto con las de PPE y PXE.
- `MiIsEntireRangeCommitted` convertia el puntero que no era.

| amd64, SMP 2 | 64 bits | 32 bits (WoW64) |
|---|---|---|
| `locktable` | 3 pruebas, 0 fallos | 3 pruebas, 0 fallos |
| `pdecount` | 207 pruebas, 0 fallos | 200 pruebas, 0 fallos |

## Limites

- `locktable` necesita `NT6_WDDM_LIBERNT` en amd64. El camino de NVIDIA en i386
  usa la misma funcion, pero solo el PC real lo ejecuta.
- No hay comprobacion general de que ninguna otra ruta deje tablas vacias: la
  del final del proceso sigue siendo la que avisa.
