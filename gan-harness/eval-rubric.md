# Rubrica — Etapa 0 y 1 NT 6.0

Puntuacion total: 10 puntos. Umbral de aceptacion: 8.0.

| Criterio | Peso | 0 | 5 | 10 |
| --- | ---: | --- | --- | --- |
| Build 0x502 | 1.5 | no compila | compila parcial | `bootcd` completo |
| Build 0x600 | 1.5 | no compila | compila nucleo | `bootcd` completo |
| Arranque 0x502 | 1.5 | no arranca | arranca con fallo | llega a userland sin bugcheck |
| Arranque 0x600 | 1.5 | no arranca | arranca con fallo | llega a userland sin bugcheck |
| ABI probes | 1.0 | no existen | compilan con 0x502 | compilan 0x502/0x600 y verifican Vista |
| Catalogo de contratos | 1.0 | ausente | incompleto | 10+ diferencias con fuente y verificacion |
| Base NT 5.2 intacta | 1.0 | regresion | cambios no justificados | sin cambios de comportamiento por defecto |
| Version gate | 1.0 | ausente | solo resource | resource + serial, y el alcance del gate documentado (KSE no protege al driver en este arbol) |
| Reproducibilidad | 0.5 | sin manifiesto | manifiesto parcial | SHA256, toolchain, config y logs |
| Documentacion | 0.5 | ausente | basica | comandos, evidencia y limitaciones |

Penalizaciones:

- `main` modificada: -10.
- `_WIN32_WINNT=0x600` global: -5.
- Se activa una capacidad sin primitiva real: -5.
- Se commitea `rwverify.c` o artefactos de build: -2.

Criterio de parada: puntuacion >= 8.0 y ningun slice con build o arranque rojo.
