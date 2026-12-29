#!/usr/bin/env python3
"""Teclado USB compuesto (teclado en la interfaz 0, raton en la 1) para QEMU.

El usb-kbd de QEMU tiene una sola interfaz y no pasa por usbccgp.sys. Muchos
teclados de verdad tienen dos o mas. Este programa hace de servidor usbredir
de un teclado asi, arranca la ISO y comprueba que:
  - no salta ningun assert ni el depurador,
  - kbdhid.sys y mouhid.sys se cargan sobre las dos funciones,
  - el sistema pide los informes y una pulsacion de INTRO cambia la pantalla.

    tools/nt6/usb/compuesto.py --iso bootcd.iso --out /tmp/usb [--qemu qemu-system-i386]
"""

import argparse
import hashlib
import re
import socket
import struct
import subprocess
import threading
import time
from pathlib import Path

KEYBOARD = bytes.fromhex("05010906a101050719e029e715002501750195088102950175088103"
                         "95057501050819012905910295017503910395067508150025650507190029658100c0")
MOUSE = bytes.fromhex("05010902a1010901a1000509190129031500250195037501810295017505810305010930"
                      "093109381581257f750895038106c0c0")
DEVICE = struct.pack("<BBHBBBBHHHBBBB", 18, 1, 0x0200, 0, 0, 0, 8, 0x1209, 0x0001, 0x0100, 1, 2, 0, 1)


def interface(number, protocol, report, endpoint, size):
    return (struct.pack("<9B", 9, 4, number, 0, 1, 3, 1, protocol, 0) +
            struct.pack("<BBHBBBH", 9, 0x21, 0x0111, 0, 1, 0x22, len(report)) +
            struct.pack("<BBBBHB", 7, 5, endpoint, 3, size, 10))


BODY = interface(0, 1, KEYBOARD, 0x81, 8) + interface(1, 2, MOUSE, 0x82, 8)
CONFIG = struct.pack("<BBHBBBBB", 9, 2, 9 + len(BODY), 2, 1, 0, 0xA0, 50) + BODY
STRINGS = {0: b"\x04\x03\x09\x04"}
for number, text in ((1, "ReactOS Gaming"), (2, "Teclado compuesto")):
    data = text.encode("utf-16-le")
    STRINGS[number] = bytes((len(data) + 2, 3)) + data


class Device:
    """Protocolo usbredir 0.7, con identificadores de 32 bits."""

    def __init__(self, sock):
        self.sock = sock
        self.lock = threading.Lock()
        self.receiving = set()
        self.idle = set()
        self.wide = False

    def send(self, kind, ident, body):
        with self.lock:
            self.sock.sendall(struct.pack("<III", kind, len(body), ident) + body)

    def read(self, count):
        data = b""
        while len(data) < count:
            chunk = self.sock.recv(count - len(data))
            if not chunk:
                raise EOFError
            data += chunk
        return data

    def control(self, ident, body):
        endpoint, request, rtype, _, value, index, length = struct.unpack_from("<BBBBHHH", body)
        data, status = b"", 0
        if request == 6 and rtype in (0x80, 0x81):
            kind, number = value >> 8, value & 0xFF
            data = {1: DEVICE, 2: CONFIG}.get(kind)
            if kind == 3:
                data = STRINGS.get(number)
            elif kind == 0x22:
                data = (KEYBOARD, MOUSE)[index & 1]
            elif kind == 0x21:
                data = CONFIG[18:27] if not index & 1 else CONFIG[43:52]
            if data is None:
                data, status = b"", 4
        elif rtype == 0xA1:
            data = b"\0" * length
        elif rtype == 0x80 and request == 0:
            data = b"\0\0"
        elif rtype == 0x21 and request == 0x0A:
            self.idle.add(index & 0xFF)
        if rtype & 0x80:
            data = data[:length]
            size = len(data)
        else:
            size = length if not status else 0
        self.send(100, ident, struct.pack("<BBBBHHH", endpoint, request, rtype, status, value, index, size) + data)

    def run(self):
        version = b"compuesto".ljust(64, b"\0")
        self.send(0, 0, version + struct.pack("<I", 1 << 1 | 1 << 4))
        kind, length, _ = struct.unpack("<III", self.read(12))
        assert kind == 0
        self.read(length)
        kinds, intervals, owners, sizes = bytearray(b"\xff" * 32), bytearray(32), bytearray(32), [0] * 32
        for slot, size in ((0, 8), (16, 8)):
            kinds[slot], sizes[slot] = 0, size
        for slot, owner in ((17, 0), (18, 1)):
            kinds[slot], intervals[slot], owners[slot], sizes[slot] = 3, 10, owner, 8
        self.send(5, 0, bytes(kinds + intervals + owners) + struct.pack("<32H", *sizes))
        self.send(4, 0, struct.pack("<I", 2) + bytes((0, 1)).ljust(32, b"\0") + bytes((3, 3)).ljust(32, b"\0") +
                  bytes((1, 1)).ljust(32, b"\0") + bytes((1, 2)).ljust(32, b"\0"))
        self.send(1, 0, struct.pack("<BBBBHHH", 1, 0, 0, 0, 0x1209, 0x0001, 0x0100))
        while True:
            kind, length, ident = struct.unpack("<III", self.read(12))
            body = self.read(length)
            if kind == 100:
                self.control(ident, body)
            elif kind == 6:
                self.send(8, ident, bytes((0, body[0])))
            elif kind == 7:
                self.send(8, ident, bytes((0, 1)))
            elif kind == 9:
                self.send(11, ident, bytes((0, body[0], body[1])))
            elif kind == 10:
                self.send(11, ident, bytes((0, body[0], 0)))
            elif kind == 15:
                self.receiving.add(body[0])
                self.send(17, ident, bytes((0, body[0])))
            elif kind == 16:
                self.receiving.discard(body[0])
                self.send(17, ident, bytes((0, body[0])))

    def key(self, usage):
        for number, code in enumerate((usage, 0)):
            self.send(103, 1000 + number, struct.pack("<BBH", 0x81, 0, 8) + bytes((0, 0, code, 0, 0, 0, 0, 0)))
            time.sleep(0.1)


def screen(monitor, path):
    with socket.socket(socket.AF_UNIX) as sock:
        sock.connect(str(monitor))
        time.sleep(0.2)
        sock.sendall(f"screendump {path}\n".encode())
        time.sleep(0.7)
    data = path.read_bytes()
    pixels = data.split(None, 4)[4]
    return hashlib.sha1(data).hexdigest(), len(set(zip(pixels[0::3], pixels[1::3], pixels[2::3])))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--iso", required=True)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--qemu", default="qemu-system-x86_64")
    parser.add_argument("--timeout", type=int, default=110)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    log, monitor, redir = (args.out / name for name in ("serial.log", "mon.sock", "redir.sock"))
    for path in (log, monitor, redir):
        path.unlink(missing_ok=True)
    server = socket.socket(socket.AF_UNIX)
    server.bind(str(redir))
    server.listen(1)
    qemu = subprocess.Popen([
        args.qemu, "-machine", "pc,accel=kvm", "-cpu", "host,-svm,-vmx", "-smp", "2", "-m", "1536",
        "-cdrom", args.iso, "-boot", "d", "-display", "none", "-no-reboot",
        "-serial", f"file:{log}", "-monitor", f"unix:{monitor},server,nowait",
        "-device", "piix3-usb-uhci,id=uhci", "-chardev", f"socket,id=redir,path={redir}",
        "-device", "usb-redir,chardev=redir,bus=uhci.0"], stderr=open(args.out / "qemu.err", "w"))
    results = []
    try:
        server.settimeout(10)
        device = Device(server.accept()[0])

        def serve():
            try:
                device.run()
            except (EOFError, OSError):
                pass
        threading.Thread(target=serve, daemon=True).start()
        start = time.monotonic()
        text, changed, last, same, desktop = b"", False, None, 0, None
        while time.monotonic() - start < args.timeout and qemu.poll() is None:
            time.sleep(1)
            text = log.read_bytes().replace(b"\0", b"") if log.exists() else b""
            if re.search(rb"Assertion failed|Fatal System|kdb:>", text):
                break
            if b"seeded desktop" not in text:
                continue
            desktop = desktop or time.monotonic()
            if 0x81 not in device.receiving:
                if time.monotonic() - desktop > 15:
                    break
                continue
            # La primera pagina del asistente (la unica imagen con un logotipo de
            # muchos colores), cuando deja de cambiar
            now, colors = screen(monitor, args.out / "antes.ppm")
            same = same + 1 if now == last and colors > 1000 else 0
            last = now
            if same >= 3:
                device.key(0x28)
                time.sleep(3)
                changed = screen(monitor, args.out / "despues.ppm")[0] != now
                break
        found = re.search(rb"Assertion failed: [^\r\n]*[\r\n]+[^\r\n]*", text)
        results = [
            ("sin assert ni depurador", not found and not re.search(rb"Fatal System|kdb:>", text)),
            ("usbccgp.sys", b"usbccgp.sys" in text.lower() or b"USBCCGP" in text),
            ("kbdhid.sys", b"kbdhid.sys" in text),
            ("mouhid.sys", b"mouhid.sys" in text),
            ("pide los informes del teclado", 0x81 in device.receiving),
            ("pide los informes del raton", 0x82 in device.receiving),
            ("INTRO cambia la pantalla", changed),
        ]
        if found:
            print(found.group(0).decode("latin-1"))
    finally:
        qemu.kill()
        server.close()
    failures = 0
    for name, good in results:
        failures += not good
        print(f"{'bien ' if good else 'FALLO'} {name}")
    print(f"{len(results)} pruebas, {failures} fallos, {time.monotonic() - start:.0f} s")
    return failures != 0


if __name__ == "__main__":
    raise SystemExit(main())
