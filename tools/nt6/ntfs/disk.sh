#!/bin/sh
# Disk of tools/nt6/ntfs/ntfs.c (needs ntfs-3g and access to /dev/fuse)
#   disk.sh make  <disk.raw> [MB]   MBR disk with one NTFS partition and files
#   disk.sh check <disk.raw>        what the test left, seen from Linux
# Partition at 1 MB. The pattern of the files is the one of ntfs.c.
set -e
action=$1 disk=$2
case "$action" in make|check) ;; *) sed -n 2,6p "$0"; exit 2;; esac
dir=$(mktemp -d "${TMPDIR:-/tmp}/ntfsdisk.XXXXXX")
part=$dir/part.img mnt=$dir/mnt
mkdir "$mnt"
trap 'fusermount -u "$mnt" 2>/dev/null || true; rm -f "$part"; rmdir "$mnt" "$dir" 2>/dev/null || true' EXIT

pattern() { # file size seed
    python3 - "$@" <<'P'
import array, sys
name, size, seed = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
words = array.array('I', ((i * 2654435761 + seed) & 0xffffffff for i in range((size + 3) // 4)))
data = words.tobytes()[:size]
if sys.argv[4] == 'write':
    open(name, 'wb').write(data)
else:
    print('bien' if open(name, 'rb').read() == data else 'DISTINTO', name.split('/mnt/')[1])
P
}

if [ "$action" = make ]; then
    mb=${3:-300}
    truncate -s "$mb"M "$part"
    mkntfs -q -F -f -p 2048 -H 255 -S 63 -s 512 -L PRUEBAS "$part" $(( (mb << 20) / 512 ))
    ntfs-3g "$part" "$mnt"
    mkdir -p "$mnt/linux/muchos"
    pattern "$mnt/linux/grande.bin" 5000001 7 write
    echo "hola desde linux" > "$mnt/linux/pequeño.txt"
    i=0; while [ $i -lt 700 ]; do printf %d $i > "$mnt/linux/muchos/$(printf f%04d.txt $i)"; i=$((i + 1)); done
    fusermount -u "$mnt"
    python3 - "$disk" "$part" <<'P'
import shutil, struct, sys, os
size = os.path.getsize(sys.argv[2])
mbr = bytearray(512)
mbr[440:444] = b'NTFS'
mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 7, b'\xfe\xff\xff', 2048, size // 512)
mbr[510:512] = b'\x55\xaa'
with open(sys.argv[1], 'wb') as d, open(sys.argv[2], 'rb') as p:
    d.write(mbr); d.seek(1 << 20); shutil.copyfileobj(p, d, 1 << 20)
P
    ls -la "$disk"
else
    dd if="$disk" of="$part" bs=1M skip=1 conv=sparse status=none
    ntfsfix -n "$part" | sed 's/^/  ntfsfix: /' || true
    ntfs-3g -o ro "$part" "$mnt"
    pattern "$mnt/linux/grande.bin" 5000001 7 check
    pattern "$mnt/prueba/cache.bin" 3000000 2 check
    pattern "$mnt/prueba/directo.bin" 4194304 3 check
    pattern "$mnt/prueba/mapa.bin" 1048576 21 check
    pattern "$mnt/prueba/subdos/movido.bin" 5000 9 check
    pattern "$mnt/prueba/enlace.bin" 5000 9 check
    pattern "$mnt/prueba/velocidad.bin" 50331648 31 check
    echo "muchos: $(ls "$mnt/prueba/muchos" | wc -l) (750), hilos: $(ls "$mnt/prueba/hilos" | wc -l) (104)"
    find "$mnt" -type f -exec cat {} + > /dev/null && echo "todo se lee"
    fusermount -u "$mnt"
fi
