"""Write fxaa.h (shader bytecode used by game.cpp) from the user's own Dishonored install.
usage: extract_fixtures.py <GlobalShaderCache-PC-D3D-SM3.bin> <fxaa.h>
The offsets are Dishonored's. The output is game content: do not commit or ship it."""
import struct, sys
d = open(sys.argv[1], 'rb').read()
fog = d.rfind(b'CTAB', 0, d.find(b'gLayerColors\0')) - 8
with open(sys.argv[2], 'w') as o:
    for name, p in (('kFxaa', 0x1776a), ('kFinal', 0x10002), ('kShadow', 0x1ad68), ('kFog', fog)):
        if struct.unpack_from('<I', d, p)[0] != 0xffff0300:
            sys.exit(f'{name}: no ps_3_0 shader at {p:#x}; this cache is a different version')
        e = p + 4
        while (t := struct.unpack_from('<I', d, e)[0]) != 0xffff:
            e += 4 * (1 + ((t >> 16) & 0x7fff if t & 0xffff == 0xfffe else (t >> 24) & 15))
        words = struct.unpack('<%dI' % ((e + 4 - p) // 4), d[p:e + 4])
        o.write('static const DWORD %s[]={' % name + ','.join('0x%X' % x for x in words) + '};\n')
