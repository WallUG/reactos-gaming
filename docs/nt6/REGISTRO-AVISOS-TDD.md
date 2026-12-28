# Avisos de cambio del registro

## Alcance

`NtNotifyChangeKey`, `NtNotifyChangeMultipleKeys` y `RegNotifyChangeKeyValue`. Los
piden `ctfmon`, `mmdevapi`, `netprofm`, `crypt32` y `btrfs`.

## RED

`tools/nt6/registry/notify.c`, 51 comprobaciones. Antes, la primera ya fallaba:
`RegNotifyChangeKeyValue` daba error 1 porque el nucleo no lo implementaba.

## Implementacion y GREEN

`ntoskrnl/config/cmnotify.c`, segun el diseno de LiberNT: un bloque por clave
vigilada y una respuesta por aviso pedido. Dos cerrojos, uno para cada cosa.

| Sistema | Resultado |
| --- | --- |
| amd64, SMP 2 | 51 pruebas, 0 fallos |
| WoW64, SMP 2 | 51 pruebas, 0 fallos |
| i386, 1 y 2 CPU | 51 pruebas, 0 fallos |

Pruebas de Wine en amd64: `advapi32:registry` baja de 66 a 53 fallos y `ntdll:reg` de
76 a 55. Los que quedan ya estaban y no son de avisos.

En que se separa de LiberNT: no pierde un cambio que llega mientras se registra el
aviso, no escribe en la pila de una llamada ya terminada, senala el evento aunque el
hilo muera, y redirige la segunda clave de un programa de 32 bits.

## Limites

- La seguridad de las claves no se guarda (`CmpSetSecurityDescriptor` no hace nada),
  asi que el aviso `REG_NOTIFY_CHANGE_SECURITY` llega sin que haya cambiado nada.
- Hay programas que hasta ahora no recibian avisos y desde ahora si. En el PC real no
  se ha probado.
