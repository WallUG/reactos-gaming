#!/usr/bin/env python3
import os
import struct
import subprocess
import sys

BUILD = os.environ.get('NT6_BUILD', '/home/demox/build-chromium')
RADDR2LINE = os.path.join(BUILD, 'host-tools/bin/raddr2line')
ROS_MODULES = {
    'ntdll.dll': 'dll/ntdll/ntdll.dll',
    'kernel32.dll': 'dll/win32/kernel32/kernel32.dll',
    'kernel32_vista.dll': 'dll/win32/kernel32/kernel32_vista/kernel32_vista.dll',
    'user32.dll': 'win32ss/user/user32/user32.dll',
    'gdi32.dll': 'win32ss/gdi/gdi32/gdi32.dll',
    'advapi32.dll': 'dll/win32/advapi32/advapi32.dll',
    'combase.dll': 'dll/win32/combase/combase.dll',
    'ole32.dll': 'dll/win32/ole32/ole32.dll',
    'ws2_32.dll': 'dll/win32/ws2_32/ws2_32.dll',
    'rpcrt4.dll': 'dll/win32/rpcrt4/rpcrt4.dll',
    'mswsock.dll': 'dll/win32/mswsock/mswsock.dll',
    'msafd.dll': 'dll/win32/msafd/msafd.dll',
    'shell32.dll': 'dll/win32/shell32/shell32.dll',
    'dwrite.dll': 'dll/directx/wine/dwrite/dwrite.dll',
}


def rva_str(d, rva):
    n = struct.unpack_from('<I', d, rva)[0]
    return d[rva + 4:rva + 4 + n].decode('utf-16le', 'replace')


def symbolize(name, offset):
    rel = ROS_MODULES.get(name.lower())
    if not rel or not os.path.exists(RADDR2LINE):
        return ''
    out = subprocess.run([RADDR2LINE, os.path.join(BUILD, rel), '%x' % offset],
                         capture_output=True, text=True).stdout.strip()
    return out.split('\n')[0] if out else ''


def where(modules, addr):
    for base, msize, name in modules:
        if base <= addr < base + msize:
            short = name.split('\\')[-1]
            return short, addr - base
    return None, None


def describe(modules, addr):
    short, offset = where(modules, addr)
    if short is None:
        return '?'
    sym = symbolize(short, offset)
    return '%s+0x%X%s' % (short, offset, (' ' + sym) if sym else '')


def main(path, scan_words):
    d = open(path, 'rb').read()
    sig, ver, nstreams, dirrva = struct.unpack_from('<4sIII', d, 0)
    if sig != b'MDMP':
        raise SystemExit('%s: no es un minidump' % path)
    streams = {}
    for i in range(nstreams):
        t, size, rva = struct.unpack_from('<III', d, dirrva + 12 * i)
        streams[t] = (size, rva)
    modules = []
    if 4 in streams:
        size, rva = streams[4]
        n = struct.unpack_from('<I', d, rva)[0]
        for i in range(n):
            o = rva + 4 + 108 * i
            base, msize = struct.unpack_from('<QI', d, o)
            name_rva = struct.unpack_from('<I', d, o + 20)[0]
            modules.append((base, msize, rva_str(d, name_rva)))
    if 6 in streams:
        size, rva = streams[6]
        tid = struct.unpack_from('<I', d, rva)[0]
        code, flags, rec, addr, nparams = struct.unpack_from('<IIQQI', d, rva + 8)
        params = struct.unpack_from('<15Q', d, rva + 40)[:nparams]
        print('excepcion: hilo %d codigo 0x%08X direccion 0x%X (%s) params %s' %
              (tid, code, addr, describe(modules, addr), [hex(p) for p in params]))
    if scan_words is None:
        for base, msize, name in modules:
            print('modulo 0x%08X %8X %s' % (base, msize, name))
        return
    if 3 in streams:
        size, rva = streams[3]
        n = struct.unpack_from('<I', d, rva)[0]
        for i in range(n):
            o = rva + 4 + 48 * i
            tid, suspend, prio_class, prio, teb = struct.unpack_from('<IIIIQ', d, o)
            stack_start, stack_size, stack_rva = struct.unpack_from('<QII', d, o + 24)
            ctx_size, ctx_rva = struct.unpack_from('<II', d, o + 40)
            eip = esp = ebp = 0
            if ctx_size >= 0xCC:
                ebp, eip = struct.unpack_from('<II', d, ctx_rva + 0xB4)
                esp = struct.unpack_from('<I', d, ctx_rva + 0xC4)[0]
            print('== hilo %d eip=0x%08X %s esp=0x%08X' % (tid, eip, describe(modules, eip), esp))
            stack = d[stack_rva:stack_rva + stack_size]
            start = max(0, esp - stack_start) if esp >= stack_start else 0
            shown = 0
            for off in range(start - start % 4, len(stack) - 3, 4):
                value = struct.unpack_from('<I', stack, off)[0]
                short, _ = where(modules, value)
                if short is None:
                    continue
                print('   [esp+0x%04X] %s' % (stack_start + off - esp, describe(modules, value)))
                shown += 1
                if shown >= scan_words:
                    break


if __name__ == '__main__':
    args = sys.argv[1:]
    scan = None
    if args and args[0].startswith('--pila='):
        scan = int(args[0].split('=', 1)[1])
        args = args[1:]
    for p in args:
        print('==', p)
        main(p, scan)
