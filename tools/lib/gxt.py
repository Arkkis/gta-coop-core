import struct,sys
d=open(sys.argv[1],'rb').read()
assert d[:4]==b'TABL'
n=struct.unpack_from('<I',d,4)[0]//12
want=set(sys.argv[2:])
for i in range(n):
    name=d[8+i*12:16+i*12].rstrip(b'\0').decode(); off=struct.unpack_from('<I',d,16+i*12)[0]
    p=off+(8 if name!='MAIN' else 0)
    assert d[p:p+4]==b'TKEY'; ks=struct.unpack_from('<I',d,p+4)[0]; kb=p+8
    q=kb+ks; assert d[q:q+4]==b'TDAT'; db=q+8
    for j in range(ks//12):
        o,k=struct.unpack_from('<I8s',d,kb+j*12); k=k.rstrip(b'\0').decode()
        if k in want:
            e=db+o; s=b''
            while d[e:e+2]!=b'\0\0': s+=d[e:e+2]; e+=2
            print(name,k,s.decode('utf-16le'))
