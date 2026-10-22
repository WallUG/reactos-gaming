# Etapa 3 — Servicios y subsistemas de usuario

Objetivo de la etapa, segun el plan: adaptar `services.exe`, `lsass.exe`,
`winlogon.exe` y `smss.exe` donde haya diferencias relevantes, y verificar que
los cambios de las bibliotecas no alteran el inicio de sesion ni la
estabilidad del escritorio.

## Verificacion de la sesion (hecha en esta ronda)

El criterio de aceptacion de la etapa ("arranque, sesion, gestion de
servicios, autenticacion y ejecucion de aplicaciones") se ha convertido en una
comprobacion automatica:

- `tools/nt6/smoke.py --profile session` exige los marcadores de la sesion
  (`SMSS`, `winlogon.exe`, `services.c`, `EventLog service`) en el log de
  serie, no solo la llegada al modo usuario.
- `tools/nt6/compare_sessions.py` compara el log de la baseline 5.2 con el de
  la variante NT 6.0: marcadores que falten, clases de error nuevas y clases
  resueltas.

Resultado con las imagenes de esta ronda:

```
baseline  : 350 lineas
candidato : 351 lineas
marcadores que faltan en el candidato : ninguno
clases de error nuevas en el candidato : ninguna
clases de error resueltas             : ninguna
RESULTADO: equivalente
```

La sesion de la variante NT 6.0 es equivalente a la de la base 5.2: los
mismos marcadores y ninguna clase de error nueva.

## Inventario de huecos reales

### 1. Contrato de configuracion del servicio (Vista)

`base/system/services/rpcserver.c:5452` (y el equivalente en ANSI) implementa
tres niveles de `ChangeServiceConfig2`/`QueryServiceConfig2`:

| Nivel | Nombre | Estado |
| --- | --- | --- |
| 1 | `SERVICE_CONFIG_FAILURE_ACTIONS` | implementado |
| 2 | `SERVICE_CONFIG_DESCRIPTION` | implementado |
| 3 | `SERVICE_CONFIG_DELAYED_AUTO_START_INFO` | implementado |
| 4 | `SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO` | **no implementado** (Vista) |
| 5 | `SERVICE_CONFIG_SERVICE_SID_INFO` | **no implementado** (Vista) |

El nivel 3 (arranque diferido) se almacena como el valor de registro
`DelayedAutoStart` (REG_DWORD) bajo `HKLM\System\CurrentControlSet\Services\<servicio>`, siguiendo el mismo patrón que los niveles 1 y 2. El test de API en `modules/rostests/apitests/advapi32/QueryServiceConfig2.c` cubre el nivel 3.

El nivel 4 y el 5 siguen sin implementarse. El nivel 4 toca el token del servicio (riesgo alto, necesita validación en el target con la GT710). El nivel 5 requiere el SID de servicio por servicio, que tampoco existe en este arbol.

Los niveles 4 y 5 tocan el token del servicio, o sea el camino de seguridad:
riesgo alto, y su validacion real necesita el PC con la GT710.

### 2. SID de servicio por servicio

Windows Vista da a cada servicio un SID propio (`S-1-5-80-...`) en su token.
En este arbol no existe: el shim KSE cubre otras cosas y el SCM no lo anade.
Los SID de cuenta de servicio si existen (`WinServiceSid` en
`base/services/nfsd/acl.c:487`), que es otra cosa.

### 3. Arranque por disparador

Los servicios con *trigger* (por ejemplo un punto de escucha RPC) no arrancan
solos. El SCM no tiene la tabla de disparadores.

### 4. Lo que ya esta cubierto

- `svchost` con grupos de servicios (`-k netsvcs`): implementado
  (`base/services/svchost/svchost.c:116`).
- `QueryServiceStatusEx` con `SC_STATUS_PROCESS_INFO`: implementado
  (`base/system/services/rpcserver.c`).
- `SERVICE_FAILURE_ACTIONS`: implementado.
- `smminit` con un condicional `NTDDI_VERSION > NTDDI_WIN7SP1`
  (`base/system/smss/sminit.c:945`).

### 5. WMI y administracion

`wmisvc` existe (`base/services/wmisvc`), pero los contratos WMI de Vista
(por ejemplo los que necesitan los servicios para publicar sus datos con los
nombres de clase de Windows 6.0) no se han revisado. Queda para una ronda
posterior, con el componente de WMI presente.

## Orden recomendado

1. **Nivel 3 (`SERVICE_CONFIG_DELAYED_AUTO_START_INFO`)** — es el que mas
   afecta a las aplicaciones moderne. Antes hay que decidir como se extiende
   el esquema del almacen de servicios sin romper las instalaciones
   existentes (opcion: un almacen nuevo o una version del esquema con
   conversion).
2. **SID de servicio por servicio** — necesita el camino del token del
   servicio y la validacion en el target con la GT710.
3. **Disparadores de servicio** — menos impacto inmediato.
4. **Contratos WMI** — depende de lo que se Priorice.

Los tres primeros necesitan el PC de pruebas con la GT710 para su validacion
final (que es justamente lo que bloquea la fase F1).
