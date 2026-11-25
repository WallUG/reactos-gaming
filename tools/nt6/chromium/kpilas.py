#!/usr/bin/env python3
import os
import re
import subprocess
import sys

BUILD = os.environ.get('NT6_BUILD', '/home/demox/build-chromium')
RADDR2LINE = os.path.join(BUILD, 'host-tools/bin/raddr2line')


def find_binary(name):
    for root, dirs, files in os.walk(BUILD):
        if name.lower() in (f.lower() for f in files):
            for f in files:
                if f.lower() == name.lower():
                    return os.path.join(root, f)
    return None


def main(path):
    text = open(path, encoding='utf-8', errors='ignore').read().replace('\r', '')
    modules = []
    for m in re.finditer(r'NT6STACK mod ([0-9A-Fa-f]+) ([0-9a-f]+) (\S+)', text):
        modules.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3)))
    binaries = {}

    def describe(addr):
        for base, size, name in modules:
            if base <= addr < base + size:
                if name not in binaries:
                    binaries[name] = find_binary(name)
                binary = binaries[name]
                sym = ''
                if binary and os.path.exists(RADDR2LINE):
                    sym = subprocess.run([RADDR2LINE, binary, '%x' % (addr - base)],
                                         capture_output=True, text=True).stdout.strip().split('\n')[0]
                return '%s+0x%X %s' % (name, addr - base, sym)
        return '?'

    for line in text.split('\n'):
        m = re.search(r'NT6STACK tid (\d+) espera (\d+) eip ([0-9A-Fa-f]+)', line)
        if m:
            print('== hilo %s espera=%s eip %s' % (m.group(1), m.group(2), describe(int(m.group(3), 16))))
            continue
        m = re.search(r'NT6STACK   ([0-9A-Fa-f]+)', line)
        if m:
            print('     %s' % describe(int(m.group(1), 16)))


if __name__ == '__main__':
    main(sys.argv[1])
