#!/bin/bash
# Sincroniza la imagen del banco con el disco USB de la maquina real.
#
# La imagen se hace copiando el disco ya instalado, para poder depurar el
# driver propietario de NVIDIA con el sistema tal y como queda tras la
# instalacion (minipuerto registrado, registro con el servicio, etc.).
#
# Uso:
#   sudo tools/nt6/bench-disk-sync.sh [DISPOSITIVO] [IMAGEN]
#
# Por defecto: /dev/sde1 y /home/demox/bench-disk.img
set -e

DEVICE="${1:-/dev/sde1}"
IMAGE="${2:-/home/demox/bench-disk.img}"
MOUNT=/mnt/bench
OFFSET=$((2048 * 512))

if [ ! -b "$DEVICE" ]; then
    echo "No existe el dispositivo $DEVICE" >&2
    exit 1
fi

# 1) El MBR original (tabla de particiones) y un hueco para la particion.
if [ ! -f "$IMAGE" ]; then
    dd if="$DEVICE" of="$IMAGE" bs=512 count=1 conv=notrunc 2>/dev/null
    truncate -s 4G "$IMAGE"
fi

# 2) La particion FAT32 va en el offset de 1 MiB (LBA 2048).
LOOP=$(losetup --find --show -o $OFFSET "$IMAGE")
mkdir -p "$MOUNT"
mount "$LOOP" "$MOUNT"

# 3) Copia del contenido con tar, que conserva los nombres con acentos.
mkdir -p /tmp/bench-src
mountpoint -q /mnt/reactos || mount "$DEVICE" /mnt/reactos
(cd /mnt/reactos && tar cf - . 2>/dev/null) | (cd "$MOUNT" && tar xf - 2>/dev/null) || true

# 4) La tabla de particiones tiene que announcing el tamano real de la imagen.
python3 - "$IMAGE" <<'PY'
import struct, sys
path = sys.argv[1]
with open(path, "r+b") as f:
    mbr = bytearray(f.read(512))
    sectors = (4 * 1024 * 1024 * 1024 // 512) - 2048
    mbr[446 + 12:446 + 16] = sectors.to_bytes(4, "little")
    f.seek(0)
    f.write(mbr)
PY

sync
umount "$MOUNT"
losetup -d "$LOOP"
chown "$(id -u):$(id -g)" "$IMAGE" 2>/dev/null || true
echo "Imagen del banco actualizada: $IMAGE"
