#!/usr/bin/env python3
import struct
import sys


def rva_str(d, rva):
    n = struct.unpack_from('<I', d, rva)[0]
    return d[rva + 4:rva + 4 + n].decode('utf-16le', 'replace')


def main(path):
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
        where = '?'
        for base, msize, name in modules:
            if base <= addr < base + msize:
                where = '%s+0x%X' % (name.split('\\')[-1], addr - base)
        print('excepcion: hilo %d codigo 0x%08X direccion 0x%X (%s) params %s' %
              (tid, code, addr, where, [hex(p) for p in params]))
    for base, msize, name in modules:
        print('modulo 0x%08X %8X %s' % (base, msize, name))


if __name__ == '__main__':
    for p in sys.argv[1:]:
        print('==', p)
        main(p)
