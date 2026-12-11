import struct, sys
d = open(sys.argv[1], 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
nsec = struct.unpack_from('<H', d, pe + 6)[0]; optsz = struct.unpack_from('<H', d, pe + 20)[0]
opt = pe + 24; imp_rva = struct.unpack_from('<I', d, opt + 112 + 8)[0]
secs = [struct.unpack_from('<8sIIII', d, opt + optsz + i * 40) for i in range(nsec)]
def off(rva):
    for n, vs, va, rs, ro in secs:
        if va <= rva < va + max(vs, rs): return rva - va + ro
i = off(imp_rva); names = []
while True:
    ilt, ts, fc, name, iat = struct.unpack_from('<IIIII', d, i)
    if name == 0: break
    o = off(name); names.append(d[o:d.index(b'\0', o)].decode()); i += 20
print('\n'.join(sorted(names, key=str.lower)))
