"""tira de um pacote .fwsc feito com a fm1-base os 3 arquivos do SDK AC79 e confere pelo SHA-256 fixado em build.py
   extrai_sdk.py PACOTE.fwsc DESTINO   (DESTINO vira um AC79_SDK minimo: cpu/wl82/tools/...)"""
import sys, struct, hashlib
from pathlib import Path
sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parents[1] / 'base' / 'tools'))
import fm1pkg_make as M
SHA = {"uboot.boot": "4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4",
       "cfg_tool.bin": "276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b",
       "cfg/eq_cfg_hw.bin": "41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d"}
raw = Path(sys.argv[1]).read_bytes(); dst = Path(sys.argv[2]) / 'cpu/wl82/tools'
ident = ''.join(chr((raw[i * 0x30 + 0x2F] - i - 1) & 255) for i in range(20) if raw[i * 0x30 + 0x2F] != 0x7D)
lg = bytearray(b''.join(raw[i * 0x30:i * 0x30 + 0x2F] for i in range(20)) + raw[20 * 0x30:])
h = bytearray(lg[:0x40]); M.enc(h, 0, 0x40)
total, n = struct.unpack_from('<IH', h, 4)
files = {}
for i in range(n):
    e = bytearray(lg[0x40 + i * 0x50:0x90 + i * 0x50]); M.enc(e, 0, 0x50)
    typ, ix, crc, _, off, ln, _ = struct.unpack_from('<HHHHIII', e, 0)
    name = bytes(e[0x40:]).split(b'\0')[0].decode()
    files[name] = bytes(lg[off:off + ln]); assert M.crc16(files[name]) == crc, name
print('pacote:', ident, len(raw), 'B;', {k: len(v) for k, v in files.items()})
f = bytearray(files['flash.bin'])
def ent(buf, o):
    crc, dcrc, off, size, fl, rs, ix, nm = struct.unpack_from('<HHIIBBH16s', buf, o)
    return dcrc, off, size, nm.split(b'\0')[0].decode(errors='replace')
head = bytearray(f[:0x200])
for o in range(0, len(head), 32): M.enc(head, o, 32)
out = {}
for o in range(32, 32 * 5, 32):
    dcrc, off, size, nm = ent(head, o)
    if nm == 'uboot.boot': out['uboot.boot'] = bytes(f[off:off + size]); isd = off + size
key = M.chipkey_decode(bytes(f[isd:isd + 32])); print('chave do chip', hex(key))
reg = bytearray(f[0x4000:]); M.sfc(reg, 0, len(reg), 0, key)
_, _, blk, nm = ent(reg, 0); assert nm == 'app_area_head', nm
for o in range(32, 32 * 4, 32):
    dcrc, off, size, nm = ent(reg, o)
    if nm == 'cfg_tool.bin': out[nm] = bytes(reg[off:off + size])
    if nm == 'app.bin': print('app.bin', size, 'B em', hex(off))
_, _, _, nm = ent(reg, blk); assert nm == 'cfg', nm
dcrc, off, size, nm = ent(reg, blk + 32); assert nm == 'eq_cfg_hw.bin', nm
out['cfg/eq_cfg_hw.bin'] = bytes(reg[blk + off:blk + off + size])
ok = True
for k, v in out.items():
    good = hashlib.sha256(v).hexdigest() == SHA[k]; ok &= good
    print(f'  {k}: {len(v)} B, SHA-256 {"confere" if good else "NAO CONFERE"}')
if ok and len(out) == 3:
    for k, v in out.items():
        (dst / k).parent.mkdir(parents=True, exist_ok=True); (dst / k).write_bytes(v)
    print('gravado em', dst)
else:
    sys.exit('nada gravado')
