import struct

try:
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32
except ImportError:
    Cs = None


class PE:
    def __init__(self, path):
        self.path = path
        self.d = open(path, 'rb').read()
        d = self.d
        pe = struct.unpack_from('<I', d, 0x3c)[0]
        nsec = struct.unpack_from('<H', d, pe + 6)[0]
        optsz = struct.unpack_from('<H', d, pe + 20)[0]
        opt = pe + 24
        self.imagebase = struct.unpack_from('<I', d, opt + 28)[0]
        so = opt + optsz
        self.sec = []
        for i in range(nsec):
            off = so + 40 * i
            name = d[off:off + 8].rstrip(b'\0').decode('latin1')
            vs, va, rs, ro = struct.unpack_from('<IIII', d, off + 8)
            ch = struct.unpack_from('<I', d, off + 36)[0]
            self.sec.append((name, va, vs, ro, rs, ch))
        self.md = Cs(CS_ARCH_X86, CS_MODE_32) if Cs else None

    def fo(self, rva):
        for n, va, vs, ro, rs, ch in self.sec:
            if va <= rva < va + max(vs, rs):
                return ro + (rva - va)
        return None

    def secname(self, rva):
        for n, va, vs, ro, rs, ch in self.sec:
            if va <= rva < va + max(vs, rs):
                return n
        return '?'

    def show(self, rva, count=40, label=''):
        a = self.fo(rva)
        if a is None:
            print("RVA 0x%X fuera de las secciones" % rva)
            return
        print("===== %s (RVA 0x%X, %s, file 0x%X) =====" % (label, rva, self.secname(rva), a))
        if self.md is None:
            print("  (capstone no esta instalado)")
            return
        body = self.d[a:a + count]
        for i in self.md.disasm(body, rva):
            print("  %08X  %-8s %s" % (i.address, i.mnemonic, i.op_str))

    def find(self, needle, sections=None):
        """Busca una cadena de bytes y devuelve la lista de RVA donde aparece."""
        out = []
        for n, va, vs, ro, rs, ch in self.sec:
            if sections and n not in sections:
                continue
            body = self.d[ro:ro + rs]
            start = 0
            while True:
                k = body.find(needle, start)
                if k < 0:
                    break
                out.append((va + k, n))
                start = k + 1
        return out

    def show_range(self, rva, end, label=''):
        """Desensambla de rva a end (RVA)."""
        a = self.fo(rva)
        if a is None:
            print("RVA 0x%X fuera de las secciones" % rva)
            return
        print("===== %s RVA 0x%X..0x%X =====" % (label, rva, end))
        body = self.d[a:a + (end - rva)]
        for i in self.md.disasm(body, rva):
            print("  %08X  %-8s %s" % (i.address, i.mnemonic, i.op_str))


if __name__ == '__main__':
    import sys
    p = PE(sys.argv[1])
    rva = int(sys.argv[2], 0)
    cnt = int(sys.argv[3], 0) if len(sys.argv) > 3 else 64
    p.show(rva, cnt)
