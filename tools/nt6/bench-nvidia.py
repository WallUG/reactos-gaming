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
    parser.add_argument("--break-rva", type=lambda s: int(s, 0), default=None,
                        help="breakpoint en un RVA del driver de NVIDIA (se usa la base del log)")
    parser.add_argument("--break-rvas", default=None,
                        help="varios RVA separados por comas: se pone un breakpoint en cada uno")
    parser.add_argument("--menu-downs", type=int, default=8,
                        help="cuantas entradas hacia abajo en el menu de freeldr (0=ReactOS, 1=Debug, 2=KdSerial)")
    parser.add_argument("--no-spc", action="store_true",
                        help="no pulsar espacio al arrancar: el freeldr del disco toma el control y usa su freeldr.ini")
    parser.add_argument("--follow-crash", action="store_true",
                        help="lee el RVA del access violation del driver en el log y lo pone de breakpoint")
    parser.add_argument("--break-abs", type=lambda s: int(s, 0), default=None,
                        help="breakpoint en una direccion absoluta (no depende de la base del driver)")
    parser.add_argument("--crash-rva", type=lambda s: int(s, 0), default=None,
                        help="RVA del driver donde poner el breakpoint (lo calcula --follow-crash)")
    parser.add_argument("--no-relaunch", action="store_true",
                        help="no relanzar el banco tras calcular el RVA del crash")
    args = parser.parse_args()
    if args.crash_rva is not None:
        args.break_rvas = hex(args.crash_rva)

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
            if not args.no_spc:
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
        threading.Thread(target=press_keys, args=(args.menu_downs,), daemon=True).start()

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
            # Si el kernel ya ha petado y el bugcheck apunta a una direccion
            # del driver, se pone el breakpoint ahi: el proximo "cont" para
            # justo en la instruccion que falla.
            if args.follow_crash and b"Fatal System Error" in buffer:
                import re as _re
                bm = _re.search(rb"nvlddmkm\.sys at ([0-9A-Fa-f]+)", buffer)
                fm = _re.search(rb"\*\*\* Fatal System Error: 0x[0-9a-f]+\s*\n\s*\(([^)]*)\)", buffer)
                if bm and fm:
                    drvbase = int(bm.group(1), 16)
                    for part in [x.strip() for x in fm.group(1).split(b",")]:
                        if part.startswith(b"0x"):
                            addr = int(part, 16)
                            if drvbase <= addr < drvbase + 0x300000:
                                print("breakpoint en el punto del crash: 0x%X" % addr)
                                client.sendall(("bpx 0x%X\n" % addr).encode())
                                time.sleep(1.0)
                                client.sendall(b"cont\n")
                                time.sleep(2.0)
                                sent = True
                                pending = b""
                                break

            # Breakpoint en una direccion de dxgkrnl (o de otro modulo) leida
            # del propio log: la base del driver se lee de la linea de carga
            # y el RVA se aplica sobre ella.
            # Breakpoint en una direccion absoluta: no depende de la base
            # con la que se haya cargado el modulo.
            if args.break_abs is not None and b"boipt" in pending:
                print("breakpoint absoluto en 0x%X" % args.break_abs)
                client.sendall(("bpx 0x%X\n" % args.break_abs).encode())
                time.sleep(1.0)
                client.sendall(b"cont\n")
                time.sleep(2.0)
                sent = True
                pending = b""
                continue

            if args.break_rva is not None and b"nvlddmkm.sys at " in pending:
                import re as _re
                match = _re.search(rb"nvlddmkm\.sys at ([0-9A-Fa-f]+)", pending)
                if match:
                    base = int(match.group(1), 16)
                    address = base + args.break_rva
                    print("breakpoint en 0x%X" % address)
                    client.sendall(("bpx 0x%X\n" % address).encode())
                    time.sleep(1.5)
                    client.sendall(b"cont\n")
                    time.sleep(2.0)
                    sent = True
                    pending = b""
                    continue

            if (args.break_driver or args.break_rvas) and b"nvlddmkm.sys at " in pending:
                import re as _re
                match = _re.search(rb"nvlddmkm\.sys at ([0-9A-Fa-f]+)", pending)
                if match:
                    base = int(match.group(1), 16)
                    if args.break_rvas:
                        rvas = [int(x.strip(), 0) for x in args.break_rvas.split(",")]
                    elif args.break_rva is not None:
                        rvas = [args.break_rva]
                    elif getattr(args, "crash_rva", None) is not None:
                        rvas = [args.crash_rva]
                    else:
                        rvas = [DRIVER_ENTRY_RVA]
                    for rva in rvas:
                        client.sendall(("bpx 0x%X\n" % (base + rva)).encode())
                        time.sleep(0.4)
                    time.sleep(1.5)
                    client.sendall(b"cont\n")
                    time.sleep(2.0)
                    client.sendall(b"bt\n")
                    time.sleep(2.0)
                    sent = True
                    pending = b""
                    continue

            if not sent and (b"boipt" in pending or b"kdb:>" in pending):
                # En modo --follow-crash, si lo que hay en pantalla es un
                # bugcheck, no se ignora: se pone el breakpoint en la
                # direccion del driver que ha fallado y se continua, para
                # que el kernel se pare justo en esa instruccion.
                if args.follow_crash and b"Fatal System Error" in buffer:
                    import re as _re
                    bm = _re.search(rb"nvlddmkm\.sys at ([0-9A-Fa-f]+)", buffer)
                    fm = _re.search(rb"\*\*\* Fatal System Error: 0x[0-9a-f]+\s*\n\s*\(([^)]*)\)", buffer)
                    if bm and fm:
                        drvbase = int(bm.group(1), 16)
                        for part in [x.strip() for x in fm.group(1).split(b",")]:
                            if part.startswith(b"0x"):
                                addr = int(part, 16)
                                if drvbase <= addr < drvbase + 0x300000:
                                    print("bugcheck: breakpoint en 0x%X" % addr)
                                    client.sendall(("bpx 0x%X\n" % addr).encode())
                                    time.sleep(1.0)
                                    client.sendall(b"cont\n")
                                    time.sleep(3.0)
                                    sent = True
                                    pending = b""
                                    break
                        if sent:
                            continue

                # El primer prompt del kernel es el de "break/ignore"; se
                # responde "i" (ignorar) y luego se mandan las ordenes.
                client.sendall(b"\n\n\ni\n")
                time.sleep(1.5)
                for command_line in args.commands.split(","):
                    # Cada orden se manda dos veces: el paginador del
                    # depurador se come a veces el primer caracter.
                    for _ in range(2):
                        # El kdb se come el primer caracter de la linea: se
                        # mandan dos retornos previos para que se los coma y
                        # la orden llegue entera.
                        client.sendall(("\n\n\n" + command_line.strip() + "\n").encode())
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
            # Si el kernel ha petado y ya tenemos el prompt del depurador,
            # no hace falta seguir esperando: el log ya tiene lo que se
            # busca (el bugcheck y sus parametros).
            if b"Fatal System Error" in buffer and b"kdb:>" in buffer:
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
    # Modo --follow-crash: se lee del log la direccion del driver donde
    # hubo el access violation y se relanza el banco con un breakpoint ahi.
    if args.follow_crash and args.crash_rva is None:
        base = None
        crash = None
        with open(serial_log, "r", encoding="utf-8", errors="ignore") as f:
            text = f.read()
        m = _re.search(r"nvlddmkm\.sys at ([0-9A-Fa-f]+)", text)
        if m:
            base = int(m.group(1), 16)
        # Los parametros del bugcheck 0x7E/0x50 son (codigo, direccion, ...)
        m = _re.search(r"\*\*\* Fatal System Error: 0x[0-9a-f]+\s*\n\s*\(([^)]*)\)", text)
        if m:
            parts = [x.strip() for x in m.group(1).split(",")]
            for part in parts:
                if part.startswith("0x") and len(part) > 6:
                    addr = int(part, 16)
                    if base is not None and base <= addr < base + 0x300000:
                        crash = addr
                        break
        # Si no hay ninguna direccion del driver, el segundo parametro del
        # bugcheck es la direccion a la que el driver intento acceder.
        if crash is None and m:
            parts = [x.strip() for x in m.group(1).split(",")]
            if len(parts) >= 2 and parts[1].startswith("0x"):
                crash = int(parts[1], 16)
        if base is not None and crash is not None:
            rva = crash - base
            print("Crash del driver en RVA 0x%X (base 0x%X, addr 0x%X)" % (rva, base, crash))
            args.crash_rva = rva
        else:
            print("No se ha encontrado el crash del driver en el log", file=sys.stderr)
            return 1

    # Si ya se sabe el RVA del crash (o se ha pedido el breakpoint), se
    # relanza el banco con el breakpoint puesto ahi: asi el depurador
    # para en la instruccion exacta que peta.
    if args.crash_rva is not None and not args.no_relaunch:
        print("Relanzando con breakpoint en RVA 0x%X" % args.crash_rva)
        new_args = list(sys.argv)
        if "--crash-rva" not in new_args:
            new_args += ["--crash-rva", hex(args.crash_rva)]
        new_args = [a for a in new_args if a != "--follow-crash"]
        os.execv(sys.executable, [sys.executable] + new_args)

    return 0


if __name__ == "__main__":
    sys.exit(main())
