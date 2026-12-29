# Evidencia TDD: cambios de la FAT que no llegaban al disco

## Alcance

Una instalacion amd64 en NVMe con dos CPU acabo con `SYSTEM` y
`SysWOW64\mmdevapi.dll` sobre los mismos clusteres. Un sector de la FAT, seis
entradas al final de una cadena, no se habia escrito en la primera fase; en la
segunda esos clusteres parecian libres y se dieron a otro fichero.

El codigo es comun a i386 y amd64, y falla tambien con una CPU.

## Pruebas

- `tools/nt6/fat/fat.c`: varios hilos crean ficheros de varios clusteres. Con
  `create` no borra ni vuelca: la FAT la guarda el escritor diferido.
- `tools/nt6/fat/check.py`: mira la imagen desde Linux. Clusteres compartidos,
  cadenas que no corresponden al tamano y copias distintas de la FAT.

Hace falta un disco lento (`throttling.iops-write=400` en QEMU): el cambio tiene
que caer mientras se escribe el sector.

## RED

Dentro de Windows todo parece correcto, porque la cache tiene el dato bueno. Tras
reiniciar, `fsck.fat -n`: "FATs differ" y trece ficheros con menos clusteres que
los de su tamano.

## Implementacion

- `fastfat/write.c`: al volcar la FAT consultaba `DirtyFatMcb`, y borraba la marca
  despues de escribir. La marca de un cambio hecho durante la escritura se
  perdia. Ahora escribe la parte de FAT de las paginas que Mm da por sucias.
- `ntoskrnl/cc/pin.c`: los sistemas de ficheros llaman a `CcSetDirtyPinnedData`
  antes de cambiar el dato, contando con que nada se escribe hasta soltar el BCB.
  Nuestro escritor diferido no espera, asi que `CcUnpinData` vuelve a marcar la
  pagina. `PinCount` y `RefCount` se cambian ya de forma sincronizada.

LiberNT lo resuelve en su gestor de cache, reescrito: no vuelca un BCB fijado.

## GREEN

- 5000 ficheros con dos y con cuatro CPU, tres veces: `fsck.fat -n` sin errores.
- Tres instalaciones completas en NVMe: `check.py`, 0 problemas.

## Limites

- Un corte de corriente durante una escritura puede dejar la FAT a medias, como
  en cualquier FAT.
- Sin validar en el PC real.
