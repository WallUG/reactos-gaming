import json
import os
import struct
import sys


class PE:
    def __init__(self, path):
        self.path = path
        self.d = open(path, 'rb').read()
        d = self.d
        pe = struct.unpack_from('<I', d, 0x3c)[0]
        if d[pe:pe + 4] != b'PE\0\0':
            raise ValueError('not PE')
        self.machine = struct.unpack_from('<H', d, pe + 4)[0]
        nsec = struct.unpack_from('<H', d, pe + 6)[0]
        optsz = struct.unpack_from('<H', d, pe + 20)[0]
        opt = pe + 24
        magic = struct.unpack_from('<H', d, opt)[0]
        self.pe64 = magic == 0x20b
        ddoff = opt + (112 if self.pe64 else 96)
        ndd = struct.unpack_from('<I', d, ddoff - 4)[0]
        self.dd = [struct.unpack_from('<II', d, ddoff + 8 * i) for i in range(min(ndd, 16))]
        so = opt + optsz
        self.sec = []
        for i in range(nsec):
            off = so + 40 * i
            vs, va, rs, ro = struct.unpack_from('<IIII', d, off + 8)
            self.sec.append((va, vs, ro, rs))

    def fo(self, rva):
        for va, vs, ro, rs in self.sec:
            if va <= rva < va + max(vs, rs):
                return ro + (rva - va)
        return None

    def cstr(self, rva):
        o = self.fo(rva)
        e = self.d.index(b'\0', o)
        return self.d[o:e].decode('latin1')

    def exports(self):
        rva, size = self.dd[0]
        if not rva:
            return {}, {}
        o = self.fo(rva)
        (_, _, _, _, _, base, nfunc, nnames, afunc, anames, aords) = struct.unpack_from('<IIHHIIIIIII', self.d, o)
        funcs = [struct.unpack_from('<I', self.d, self.fo(afunc) + 4 * i)[0] for i in range(nfunc)]
        names = {}
        byord = {}
        for i in range(nnames):
            nrva = struct.unpack_from('<I', self.d, self.fo(anames) + 4 * i)[0]
            idx = struct.unpack_from('<H', self.d, self.fo(aords) + 2 * i)[0]
            f = funcs[idx]
            fwd = self.cstr(f) if rva <= f < rva + size else None
            names[self.cstr(nrva)] = fwd
        for i, f in enumerate(funcs):
            if f:
                fwd = self.cstr(f) if rva <= f < rva + size else None
                byord[base + i] = fwd
        return names, byord

    def _thunks(self, ilt):
        out = []
        step = 8 if self.pe64 else 4
        flag = 1 << 63 if self.pe64 else 1 << 31
        o = self.fo(ilt)
        while o is not None:
            v = struct.unpack_from('<Q' if self.pe64 else '<I', self.d, o)[0]
            if not v:
                break
            if v & flag:
                out.append(('#', v & 0xffff))
            else:
                out.append(('n', self.cstr((v & 0x7fffffff) + 2)))
            o += step
        return out

    def imports(self):
        res = []
        rva, _ = self.dd[1]
        if rva:
            o = self.fo(rva)
            while True:
                ilt, _, _, name, iat = struct.unpack_from('<IIIII', self.d, o)
                if not name:
                    break
                res.append((self.cstr(name), False, self._thunks(ilt or iat)))
                o += 20
        if len(self.dd) > 13 and self.dd[13][0]:
            o = self.fo(self.dd[13][0])
            while True:
                attrs, name, _, _, iat, ilt, _, _ = struct.unpack_from('<8I', self.d, o)
                if not name:
                    break
                base = 0 if attrs & 1 else None
                if base is None:
                    imagebase = struct.unpack_from('<I', self.d, struct.unpack_from('<I', self.d, 0x3c)[0] + 24 + 28)[0]
                    name -= imagebase
                    ilt -= imagebase
                res.append((self.cstr(name), True, self._thunks(ilt)))
                o += 32
        return res


def load_sysdir(dirs):
    idx = {}
    for d in dirs:
        for root, _, files in os.walk(d):
            for f in files:
                if f.lower().endswith(('.dll', '.exe', '.drv', '.cpl', '.ocx', '.sys')):
                    idx.setdefault(f.lower(), os.path.join(root, f))
    return idx


def main():
    target_dir = sys.argv[1]
    sysdirs = sys.argv[2].split(':')
    sysidx = load_sysdir(sysdirs)
    local = {f.lower(): os.path.join(target_dir, f) for f in os.listdir(target_dir)}
    cache = {}

    def exp(path):
        if path not in cache:
            cache[path] = PE(path).exports()
        return cache[path]

    report = {}
    for f in sorted(local):
        if not f.endswith(('.exe', '.dll')):
            continue
        try:
            pe = PE(local[f])
        except Exception:
            continue
        rep = {}
        for dll, delay, syms in pe.imports():
            k = dll.lower()
            src = local.get(k) and 'app' or (sysidx.get(k) and 'reactos') or None
            entry = {'delay': delay, 'count': len(syms), 'source': src, 'missing': []}
            if src:
                names, byord = exp(local.get(k) or sysidx[k])
                for t, v in syms:
                    if t == 'n' and v not in names:
                        entry['missing'].append(v)
                    if t == '#' and v not in byord:
                        entry['missing'].append('#%d' % v)
            else:
                entry['missing'] = ['%s' % (v if t == 'n' else '#%d' % v) for t, v in syms]
            entry['path'] = local.get(k) or sysidx.get(k)
            rep[dll] = entry
        report[f] = rep
    json.dump(report, sys.stdout, indent=1)


if __name__ == '__main__':
    main()
