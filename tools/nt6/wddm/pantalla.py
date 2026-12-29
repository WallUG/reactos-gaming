#!/usr/bin/env python3
"""Escritorio de BasicDisplay y cdd en la LiveCD de amd64 (NT6_WDDM_LIBERNT).

Arranca la ISO dos veces a la vez: con la VGA de QEMU sola, y ademas con un
pci-testdev, que el HAL presenta como la GT 710 (10DE:128B). El driver de NVIDIA
lo rechaza en DxgkDdiStartDevice, y la pantalla tiene que volver a BasicDisplay.
Lo que hace el driver con la tarjeta de verdad solo se ve en el PC.

    python3 tools/nt6/wddm/pantalla.py --iso bootcd.iso --out DIR
"""

import argparse
import re
import socket
import subprocess
import threading
import time
from pathlib import Path

STOP = rb"Assertion failed|Fatal System|kdb:>"


class Machine:
    def __init__(self, iso, out, extra):
        out.mkdir(parents=True, exist_ok=True)
        self.out, self.log, self.monitor = out, out / "serial.log", out / "mon.sock"
        for path in (self.log, self.monitor):
            path.unlink(missing_ok=True)
        self.qemu = subprocess.Popen([
            "qemu-system-x86_64", "-machine", "pc,accel=kvm", "-cpu", "host,-svm,-vmx", "-smp", "2", "-m", "1536",
            "-cdrom", iso, "-boot", "d", "-display", "none", "-no-reboot", "-serial", f"file:{self.log}",
            "-monitor", f"unix:{self.monitor},server,nowait", *extra], stderr=open(out / "qemu.err", "w"))

    def text(self):
        return self.log.read_bytes().replace(b"\0", b"") if self.log.exists() else b""

    def order(self, *lines):
        with socket.socket(socket.AF_UNIX) as sock:
            sock.connect(str(self.monitor))
            for line in lines:
                time.sleep(0.2)
                sock.sendall(line.encode() + b"\n")
            time.sleep(0.7)

    def screen(self, name):
        """Tamano, pixeles y numero de colores"""
        path = self.out / name
        self.order(f"screendump {path}")
        fields = path.read_bytes().split(None, 4)
        pixels = fields[4]
        return (int(fields[1]), int(fields[2])), pixels, len(set(zip(pixels[0::3], pixels[1::3], pixels[2::3])))


def run(iso, out, extra, timeout, results):
    machine = Machine(iso, out, extra)
    size, shown, complete, last, same = (0, 0), False, False, None, 0
    try:
        start = time.monotonic()
        while time.monotonic() - start < timeout and machine.qemu.poll() is None:
            time.sleep(1)
            text = machine.text()
            if re.search(STOP, text):
                break
            if b"seeded desktop" not in text:
                continue
            # El asistente es la unica imagen con un logotipo de muchos colores
            size, pixels, colors = machine.screen("antes.ppm")
            same = same + 1 if pixels == last and colors > 1000 else 0
            last = pixels
            if same < 3:
                continue
            shown = True
            # Al mover el puntero, cdd publica todo lo que tuviera pendiente: con
            # el puntero otra vez en su sitio la imagen tiene que ser la misma
            machine.order("mouse_move 0 -20", "mouse_move 0 20")
            complete = machine.screen("despues.ppm")[1] == pixels
            break
        text = machine.text()
    finally:
        machine.qemu.kill()
    results += [
        ("sin assert ni depurador", not re.search(STOP, text)),
        ("BasicDisplay pone un modo de la BIOS", b"SOFTGPU: no POST framebuffer; set VBE mode" in text),
        ("GDI usa cdd", re.search(rb"DrvEnableSurface [^\r\n]*cdd\.dll", text)),
        ("escritorio en ese modo", size[0] >= 1024),
        ("se ve el asistente", shown),
        ("no queda dibujo sin publicar", complete),
    ]
    if extra:
        rollback = text.partition(b"restarting BasicDisplay adapter")[2]
        results += [
            ("AddDevice de NVIDIA sin clave de software", b"display software-key lookup failed" not in text and
             b"no software key yet" in text),
            ("la GPU arranca con la primera sesion", b"starts when the first session is created" in text),
            ("BasicDisplay recupera la pantalla", b"set VBE mode" in rollback and b"restored GOP display ownership" in rollback),
        ]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--iso", required=True)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--timeout", type=int, default=130)
    args = parser.parse_args()
    cases = [("vga", []), ("gpu", ["-device", "pci-testdev,membar=16M"])]
    results = {name: [] for name, _ in cases}
    threads = [threading.Thread(target=run, args=(args.iso, args.out / name, extra, args.timeout, results[name]))
               for name, extra in cases]
    start = time.monotonic()
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    total = failures = 0
    for name, checks in results.items():
        for check, good in checks:
            total += 1
            failures += not good
            print(f"{'bien ' if good else 'FALLO'} {name}: {check}")
    print(f"{total} pruebas, {failures} fallos, {time.monotonic() - start:.0f} s")
    return failures != 0 or total != 15


if __name__ == "__main__":
    raise SystemExit(main())
