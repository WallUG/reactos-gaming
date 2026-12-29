#!/bin/bash
# Monta el pendrive de ReactOS en /tmp/probe y devuelve el md5 del driver.
# El pendrive cambia de letra (/dev/sde1 <-> /dev/sdf1) y a veces se desconecta,
# asi que se prueban todas y se repara con fsck si no monta.
for p in /dev/sde1 /dev/sdf1 /dev/sdg1 /dev/sdh1; do
    [ -b "$p" ] || continue
    sudo umount /tmp/probe 2>/dev/null
    sleep 1
    if sudo mount -t vfat "$p" /tmp/probe 2>/dev/null; then
        if [ -f /tmp/probe/ReactOS/system32/drivers/dxgkrnl.sys ]; then
            echo "USB montado en $p"
            sudo md5sum /tmp/probe/ReactOS/system32/drivers/dxgkrnl.sys
            exit 0
        fi
    fi
done
echo "El USB no monta. Reparando con fsck..."
sudo fsck.vfat -a /dev/sde1 2>&1 | tail -3
sudo mount -t vfat /dev/sde1 /tmp/probe && echo "USB reparado en /dev/sde1" && sudo md5sum /tmp/probe/ReactOS/system32/drivers/dxgkrnl.sys
