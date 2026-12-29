#!/usr/bin/env python3
"""Escritorio de BasicDisplay y cdd en la LiveCD de amd64 (NT6_WDDM_LIBERNT).

Arranca la ISO tres veces a la vez: con la VGA de QEMU sola; ademas con un
pci-testdev, que el HAL presenta como la GT 710 (10DE:128B); y con las dos cosas
por UEFI. El driver de NVIDIA rechaza el pci-testdev en DxgkDdiStartDevice, y la
pantalla tiene que volver a BasicDisplay; por UEFI no llega a perderla, porque la
del firmware es de la VGA. Lo que hace el driver con la tarjeta de verdad solo se
ve en el PC.

    python3 tools/nt6/wddm/pantalla.py --iso bootcd.iso --out DIR
"""

import argparse
import re
import shutil
import socket
import subprocess
import threading
import time
from pathlib import Path

STOP = rb"Assertion failed|Fatal System|kdb:>"
OVMF = Path("/usr/share/OVMF")
GPU = ["-device", "pci-testdev,membar=16M"]


class Machine:
    def __init__(self, iso, out, extra, uefi):
        out.mkdir(parents=True, exist_ok=True)
        if uefi:
            shutil.copyfile(OVMF / "OVMF_VARS_4M.fd", out / "vars.fd")
            extra = [*extra, "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF / 'OVMF_CODE_4M.fd'}",
                     "-drive", f"if=pflash,format=raw,file={out / 'vars.fd'}"]
        self.out, self.log, self.monitor = out, out / "serial.log", out / "mon.sock"
        for path in (self.log, self.monitor):
            path.unlink(missing_ok=True)
        self.qemu = subprocess.Popen([
            "qemu-system-x86_64", "-machine", "q35,accel=kvm" if uefi else "pc,accel=kvm", "-cpu", "host,-svm,-vmx", "-smp", "2", "-m", "1536",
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


def run(iso, out, extra, uefi, timeout, results):
    machine = Machine(iso, out, extra, uefi)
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
        ("BasicDisplay hereda la pantalla del firmware", b"SOFTGPU: no POST framebuffer" not in text and
         re.search(rb"desktop ready \d+x\d+ \(scanout\)", text))
        if uefi else
        ("BasicDisplay pone un modo de la BIOS", b"SOFTGPU: no POST framebuffer; set VBE mode" in text),
        ("GDI usa cdd", re.search(rb"DrvEnableSurface [^\r\n]*cdd\.dll", text)),
        ("escritorio en ese modo", size[0] >= (640 if uefi else 1024)),
        ("se ve el asistente", shown),
        ("no queda dibujo sin publicar", complete),
    ]
    if extra:
        rollback = text.partition(b"restarting BasicDisplay adapter")[2]
        results += [
            ("AddDevice de NVIDIA sin clave de software", b"display software-key lookup failed" not in text and
             b"no software key yet" in text),
            ("la GPU arranca con la primera sesion", b"starts when the first session is created" in text),
            ("BasicDisplay conserva la pantalla del firmware", b"is not the POST device" in text and not rollback)
            if uefi else
            ("BasicDisplay recupera la pantalla", b"set VBE mode" in rollback and b"restored GOP display ownership" in rollback),
        ]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--iso", required=True)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--timeout", type=int, default=130)
    args = parser.parse_args()
    cases = [("vga", [], False), ("gpu", GPU, False), ("uefi", GPU, True)]
    results = {name: [] for name, *_ in cases}
    threads = [threading.Thread(target=run, args=(args.iso, args.out / name, extra, uefi, args.timeout, results[name]))
               for name, extra, uefi in cases]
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
    return failures != 0 or total != 24


if __name__ == "__main__":
    raise SystemExit(main())
