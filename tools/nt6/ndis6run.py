#!/usr/bin/env python3
"""Load an NDIS 6 miniport on the e1000 that QEMU emulates, in the regression image.

QEMU's default NIC is an Intel 82540EM, which the installed system binds to the
in-tree e1000.sys (NDIS 5). This tool points that service at another driver image
by editing the SYSTEM hive offline (hivexsh), and boots it with apprun.py:

  --driver e1000n6.sys   the NDIS 6 test miniport (modules/rostests/drivers/e1000n6):
                         the guest script checks DHCP, ping and ARP over it.
  --driver rtlh86.sys    the Realtek NDIS 6.0 driver of the era Vista: it is not the
                         right hardware, so what is measured is that the loader
                         resolves its imports, NdisMRegisterMiniportDriver and the
                         MiniportInitializeEx call (it answers ADAPTER_NOT_FOUND).

The ndis.sys, ntoskrnl.exe and hal.dll of the build are copied too, so the kernel
and the HAL match (the base image may come from an older build).

Example:
  python3 tools/nt6/ndis6run.py --build /home/demox/build-gaming-debug \\
      --base /home/demox/nt6-audio/base-a.qcow2 --work-dir /tmp/ndis6 \\
      --mtools-dir /home/demox/nt6-apps/mtools-deb/root/usr/bin \\
      --driver /home/demox/build-gaming-debug/modules/rostests/drivers/e1000n6/e1000n6.sys
"""

import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

GUEST_SCRIPT = r"""@echo off
dbgprint NT6APP-START
dbgprint NDIS6-WAIT
ping -n 15 127.0.0.1 > nul
dbgprint NDIS6-IPCONFIG
dbgprint --process --timeout 60 "%WINDIR%\system32\ipconfig.exe /all"
dbgprint NDIS6-PING
dbgprint --process --timeout 90 "%WINDIR%\system32\ping.exe -n 4 10.0.2.2"
dbgprint NDIS6-ARP
dbgprint --process --timeout 60 "%WINDIR%\system32\arp.exe -a"
dbgprint NT6APP-DONE
"""

SERVICE_VALUES = """cd ControlSet001\\Services\\e1000
setval 6
Type
dword:0x00000001
Start
dword:0x00000003
ErrorControl
dword:0x00000000
ImagePath
expandstring:System32\\drivers\\{image}
Group
string:NDIS
Tag
dword:0x00000001
commit
"""


def mtool(mtools_dir, name):
    return str(Path(mtools_dir) / name) if mtools_dir else name


def partition_offset(raw):
    with open(raw, "rb") as f:
        mbr = f.read(512)
    entry = mbr[446:462]
    return int.from_bytes(entry[8:12], "little") * 512


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--base", type=Path, required=True)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--driver", type=Path, required=True)
    parser.add_argument("--hal", default="halacpi.dll",
                        help="HAL of the build that matches the base image")
    parser.add_argument("--windir", default="Windows")
    parser.add_argument("--mtools-dir")
    parser.add_argument("--timeout", type=int, default=500)
    args = parser.parse_args()

    work = args.work_dir
    work.mkdir(parents=True, exist_ok=True)
    raw = work / "base.raw"
    subprocess.run(["qemu-img", "convert", "-O", "raw", str(args.base), str(raw)], check=True)
    image = f"{raw}@@{partition_offset(raw)}"
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")

    hive = work / "SYSTEM"
    subprocess.run([mtool(args.mtools_dir, "mcopy"), "-o", "-i", image,
                    f"::/{args.windir}/system32/config/SYSTEM", str(hive)],
                   check=True, env=env)
    raw.unlink()

    # setval replaces all the values of the key, so all of them are written
    subprocess.run(["hivexsh", "-w", str(hive)], check=True, text=True,
                   input=SERVICE_VALUES.format(image=args.driver.name))
    check = subprocess.run(["hivexsh", str(hive)], check=True, text=True, capture_output=True,
                           input="cd ControlSet001\\Services\\e1000\nlsval ImagePath\n").stdout
    if args.driver.name not in check:
        sys.exit(f"hive not edited: {check}")

    script = work / "ndis6.cmd"
    script.write_text(GUEST_SCRIPT.replace("\n", "\r\n"), encoding="ascii")

    drivers = f"{args.windir}/system32/drivers"
    copies = [
        f"{args.build / 'drivers/network/ndis/ndis.sys'}={drivers}/ndis.sys",
        f"{args.build / 'ntoskrnl/ntoskrnl.exe'}={args.windir}/system32/ntoskrnl.exe",
        f"{args.build / 'hal/halx86' / args.hal}={args.windir}/system32/hal.dll",
        f"{args.driver}={drivers}/{args.driver.name}",
        f"{hive}={args.windir}/system32/config/SYSTEM",
    ]
    command = [sys.executable, str(HERE / "apprun.py"), "run", "--base", str(args.base),
               "--work-dir", str(work / "run"), "--script", str(script),
               "--windir", args.windir, "--timeout", str(args.timeout)]
    if args.mtools_dir:
        command += ["--mtools-dir", args.mtools_dir]
    for copy in copies:
        command += ["--copy", copy]
    result = subprocess.run(command)

    log = (work / "run" / "serial.log").read_text(encoding="utf-8", errors="ignore")
    keys = re.compile(r"ndis6\.c|NdisMRegisterMiniportDriver|MiniportInitializeEx|missing API|"
                      r"IPv4 Address|Reply from|Packets: Sent|e1000n6: (initialized|link|Miniport)")
    for line in log.splitlines():
        if keys.search(line):
            print(line[:200])
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
