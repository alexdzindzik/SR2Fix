"""Lista/extrai arquivos de um .vpp_pc (versao 4) do Saints Row 2, so leitura. Uso: vpp.py <vpp> [nome] [saida]"""
import struct, sys, zlib

def align(x, a=0x800): return (x + a - 1) & ~(a - 1)

def read(path):
    f = open(path, 'rb'); h = f.read(0x800)
    magic, ver = struct.unpack_from('<II', h, 0)
    assert magic == 0x51890ACE and ver == 4, 'formato desconhecido'
    flags, _, n, pack, dsz, nsz, esz, usz, csz = struct.unpack_from('<9I', h, 0x14C)
    f.seek(0x800); d = f.read(dsz)
    f.seek(align(0x800 + dsz)); names = f.read(nsz)
    f.seek(align(align(0x800 + dsz) + nsz)); exts = f.read(esz)
    data0 = align(align(align(0x800 + dsz) + nsz) + esz)
    out = []
    for i in range(n):
        no, eo, _, off, size, comp, _ = struct.unpack_from('<7i', d, i * 28)
        nm = names[no:names.index(b'\0', no)].decode(); ex = exts[eo:exts.index(b'\0', eo)].decode()
        out.append((nm + '.' + ex, data0 + off, size, comp))
    return f, flags, csz, out

if __name__ == '__main__':
    f, flags, csz, files = read(sys.argv[1])
    if len(sys.argv) == 2:
        print('flags', flags, 'comprimido' if csz != 0xFFFFFFFF else 'sem compressao')
        for nm, off, size, comp in files: print(f'{size:10d} {nm}')
    else:
        for nm, off, size, comp in files:
            if nm.lower() == sys.argv[2].lower():
                assert comp == -1 and csz == 0xFFFFFFFF, 'arquivo comprimido: nao suportado'
                f.seek(off); open(sys.argv[3], 'wb').write(f.read(size)); print('ok', size); break
        else: print('nao achado')
