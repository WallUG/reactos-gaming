#!/usr/bin/env python3
"""Banco de pruebas del miniport WDDM de NVIDIA sin la GPU de verdad.

QEMU trae un dispositivo PCI de pruebas (1b36:0005) que el HAL de ReactOS
presenta como una GeForce GT 710 (10de:128b), asi que el driver propietario
se carga y se puede depurar el camino del miniport (DpiInitialize,
DxgkDdiAddDevice, DxgkDdiStartDevice) sin la tarjeta de verdad.

Uso:
    bench-nvidia.py [--iso RUTA] [--commands "bt,regs,u @eip"] [--timeout N]

Con --commands se mandan ordenes al depurador del kernel (kdb) cuando el
invitado se para en el prompt y se imprime lo que conteste.

Con --disco se arranca desde una imagen de disco en vez de desde la ISO.
Es la via rapida para depurar el driver con el sistema ya instalado: la
imagen se hace copiando el disco de la maquina real (ver --disk-make).
"""

import argparse
import os
import socket
import subprocess
import sys
import tempfile
import time

DEFAULT_ISO = "/home/demox/build-nt6nddi/bootcd.iso"
# RVA del punto de entrada del driver propietario de NVIDIA.
DRIVER_ENTRY_RVA = 0xA3E5AE


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--iso", default=DEFAULT_ISO)
    parser.add_argument("--disco", default=None,
                        help="imagen de disco desde la que arrancar (en vez de la ISO)")
    parser.add_argument("--commands", default="bt")
    parser.add_argument("--timeout", type=int, default=180)
    parser.add_argument("--memory", default="512")
    parser.add_argument("--membar", default="268435456")
    parser.add_argument("--serial-log", default=None)
    parser.add_argument("--break-driver", action="store_true",
                        help="breakpoint en el DriverEntry del driver de NVIDIA")
    args = parser.parse_args()

    work = tempfile.mkdtemp(prefix="bench-nv-")
    sock_path = os.path.join(work, "serial.sock")
    mon_path = os.path.join(work, "monitor.sock")
    serial_log = args.serial_log or os.path.join(work, "serial.log")

    command = [
        "qemu-system-i386",
        "-m", args.memory,
        "-device", "pci-testdev,membar=%s" % args.membar,
        "-display", "none",
        "-no-reboot",
        "-chardev", "socket,id=ser0,path=%s,server=on,wait=off" % sock_path,
        "-serial", "chardev:ser0",
        "-monitor", "unix:%s,server=on,wait=off" % mon_path,
    ]

    if args.disco:
        # Se adjunta la imagen del disco instalado y se arranca desde la ISO,
        # que lleva la entrada "LiveImg_FromDisk" para cargar el sistema del
        # disco con el kdb por el puerto serie.
        command += [
            "-drive", "file=%s,format=raw,if=ide,index=0,media=disk" % args.disco,
            "-cdrom", args.iso,
            "-boot", "d",
        ]
    else:
        command += ["-cdrom", args.iso, "-boot", "d"]

    process = subprocess.Popen(command, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)

    # El socket aparece cuando QEMU esta listo
    for _ in range(100):
        if os.path.exists(sock_path):
            break
        time.sleep(0.1)
    else:
        print("QEMU no arranco", file=sys.stderr)
        process.kill()
        return 1

    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    client.connect(sock_path)
    client.settimeout(1.0)

    # El arranque desde el CD (isoboot) da cinco segundos para elegir entre
    # arrancar el disco duro o FREELDR del CD, y despues freeldr muestra su
    # menu. Las teclas van por el monitor de QEMU:
    #   - "spc" durante la ventana del isoboot para que arranque FREELDR del
    #     CD en vez del disco duro;
    #   - tres flechas abajo y ENTER para elegir "ReactOS del disco" en el
    #     menu (que arranca resaltado en la entrada por defecto).
    def press_keys(downs):
        try:
            mon = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            mon.connect(mon_path)
            mon.settimeout(1.0)

            def send(key):
                try:
                    mon.sendall(b"sendkey " + key + b"\n")
                except OSError:
                    return False
                time.sleep(0.15)
                return True

            time.sleep(2.0)
            send(b"spc")
            time.sleep(2.0)
            send(b"spc")
            time.sleep(6.0)
            send(b"shift")     # la primera pulsacion se pierde: se descarta
            for _ in range(downs):
                send(b"down")
            send(b"ret")
            mon.close()
        except OSError:
            pass

    if args.disco:
        import threading
        threading.Thread(target=press_keys, args=(3,), daemon=True).start()

    import re as _re
    log = open(serial_log, "w", encoding="utf-8", errors="ignore")
    pending = b""
    deadline = time.time() + args.timeout
    sent = False
    buffer = b""

    while time.time() < deadline:
        try:
            data = client.recv(65536)
        except socket.timeout:
            data = b""
        if data:
            buffer += data
            log.write(data.decode("utf-8", "ignore"))
            log.flush()
            pending += data
            # Si se pide, se pone un breakpoint en el punto de entrada del
            # driver: la base de carga se lee del propio log (cambia en cada
            # arranque).
            if args.break_driver and b"nvlddmkm.sys at " in pending:
                import re as _re
                match = _re.search(rb"nvlddmkm\.sys at ([0-9A-Fa-f]+)", pending)
                if match:
                    base = int(match.group(1), 16)
                    address = base + DRIVER_ENTRY_RVA
                    client.sendall(("bpx 0x%X\n" % address).encode())
                    time.sleep(1.5)
                    client.sendall(b"cont\n")
                    time.sleep(2.0)
                    client.sendall(b"bt\n")
                    time.sleep(2.0)
                    sent = True
                    pending = b""
                    continue

            if not sent and (b"boipt" in pending or b"kdb:>" in pending):
                # El primer prompt del kernel es el de "break/ignore"; se
                # responde "i" (ignorar) y luego se mandan las ordenes.
                client.sendall(b"i\n")
                time.sleep(1.5)
                for command_line in args.commands.split(","):
                    # Cada orden se manda dos veces: el paginador del
                    # depurador se come a veces el primer caracter.
                    for _ in range(2):
                        # El kdb se come el primer caracter de la linea:
                        # se manda un retorno previo para que se lo coma.
                        client.sendall(("\n" + command_line.strip() + "\n").encode())
                        time.sleep(2.0)

                # Con el ESP conocido se vuelca la pila por encima: al
                # crecer hacia abajo, ahi estan los frames de la recursion.
                if "stack" in args.commands:
                    match = _re.search(rb"SS:ESP\s+0x[0-9a-f]+:0x([0-9a-f]+)", buffer)
                    if match:
                        esp = int(match.group(1), 16)
                        client.sendall(("\nx %X L 1200\n" % (esp + 0x100)).encode())
                        time.sleep(2.0)
                        # El paginador del depurador espera una tecla: sin
                        # contestarla la salida se queda a medias.
                        client.sendall(b"r\n")
                        time.sleep(3.0)
                sent = True
                pending = b""
        else:
            if process.poll() is not None:
                break

    log.close()
    try:
        client.close()
    except OSError:
        pass
    if process.poll() is None:
        process.kill()

    print("=== log serie: %s ===" % serial_log)
    text = buffer.decode("utf-8", "ignore")
    interesting = [line for line in text.splitlines()
                   if any(key in line for key in ("nvLDDMkm", "DxgKrnl", "kdb:>",
                                                 "Frames:", "Fatal", "Assertion",
                                                 "Exception"))]
    for line in interesting[-80:]:
        print(line[:150])
    return 0


if __name__ == "__main__":
    sys.exit(main())
