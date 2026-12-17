#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""PIANO LEVE: o mesmo piano com uma zona a cada 6 semitons (em vez de 3). Metade das gravacoes de ataque e dos modos;
o motor estica cada zona ate 3 semitons para cada lado. Uso: piano_leve.py piano.bin piano_leve.bin"""
import struct, sys
d = open(sys.argv[1], 'rb').read()
nz, nm, na, _ = struct.unpack('<4I', d[:16])
Z = [list(struct.unpack('<hhiii4f', d[16 + i * 32:48 + i * 32])) for i in range(nz)]
M0 = 16 + nz * 32
A0 = M0 + nm * 36
keep = Z[1::2]                                   # as zonas impares: no agudo sao as de volume mais parelho com o resto
modes, atk, zs = b'', b'', b''
for z in keep:
    note, n, first, a, alen = z[:5]
    nb = 2 * ((alen + 1) >> 1)                       # duas camadas de ADPCM, 4 bits por amostra
    zs += struct.pack('<hhiii4f', note, n, len(modes) // 36, len(atk), alen, *z[5:])
    modes += d[M0 + first * 36:M0 + (first + n) * 36]
    atk += d[A0 + a:A0 + a + nb]
    atk += b'\0' * (-len(atk) % 2)
out = struct.pack('<4I', len(keep), len(modes) // 36, len(atk), 0) + zs + modes + atk
out += b'\0' * (-len(out) % 4)
open(sys.argv[2], 'wb').write(out)
print(f"piano leve: {len(keep)} zonas, {len(modes) // 36} modos, ataques {len(atk)} B, total {len(out)} B (o completo: {len(d)} B)")
