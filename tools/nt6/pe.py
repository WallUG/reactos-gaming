import struct,subprocess,re
class PE:
    def __init__(self,path):
        self.d=open(path,'rb').read(); d=self.d
        pe=struct.unpack_from('<I',d,0x3c)[0]
        nsec=struct.unpack_from('<H',d,pe+6)[0]; optsz=struct.unpack_from('<H',d,pe+20)[0]
        opt=pe+24; self.imagebase=struct.unpack_from('<I',d,opt+28)[0]
        so=opt+optsz; self.sec=[]
        for i in range(nsec):
            off=so+40*i; name=d[off:off+8].rstrip(b'\0').decode('latin1')
            vs,va,rs,ro=struct.unpack_from('<IIII',d,off+8)
            ch=struct.unpack_from('<I',d,off+36)[0]
            self.sec.append((name,va,vs,ro,rs,ch))
    def fo(self,rva):
        for n,va,vs,ro,rs,ch in self.sec:
            if va<=rva<va+max(vs,rs): return ro+(rva-va)
        return None
    def show(self,rva,count=40,label=''):
        a=self.fo(rva)
        if a is None: print("RVA 0x%X fuera de las secciones"%rva); return
        out=subprocess.run(['objdump','-D','-b','binary','-m','i386','--start-address=0x%X'%a,'--stop-address=0x%X'%(a+count),'/tmp/opencode/e6-27/nvlddmkm.sys'],capture_output=True,text=True).stdout
        print("===== %s (RVA 0x%X, file 0x%X) ====="%(label,rva,a))
        for line in out.splitlines():
            m=re.match(r'\s+([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*(\S.*)?$',line)
            if m:
                # traducir offset de fichero -> RVA
                foff=int(m.group(1),16)
                rrva=None
                for n,va,vs,ro,rs,ch in self.sec:
                    if ro<=foff<ro+rs: rrva=va+(foff-ro); break
                print("  %08X  %-20s %s"%(rrva if rrva is not None else foff,m.group(2).strip(),(m.group(3) or '').strip()))
