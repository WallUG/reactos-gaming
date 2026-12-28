import sys,struct
d=open(sys.argv[1],'rb').read()
print(sys.argv[1],len(d),d[:4],'len',hex(struct.unpack_from('<I',d,40)[0]),'root',hex(struct.unpack_from('<I',d,36)[0]))
p=4096;end=4096+struct.unpack_from('<I',d,40)[0];bad=0
while p<end:
    if d[p:p+4]!=b'hbin': print('no hbin',hex(p)); break
    off,size=struct.unpack_from('<II',d,p+4)
    q=p+32
    while q<p+size:
        s=struct.unpack_from('<i',d,q)[0]
        if s==0 or abs(s)>size-(q-p) or abs(s)%8:
            print('bin',hex(off),'size',hex(size),'cell',hex(q-p),'size',s,d[q-32:q+48].hex()); bad+=1; break
        q+=abs(s)
    p+=size
print('malos',bad)
