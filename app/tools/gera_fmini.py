# SPDX-License-Identifier: GPL-3.0-only
# Os 200 timbres de fabrica do FMini-1 (Guilherme Ruppert, GPL-3.0) no formato do banco do PALCO (52 bytes cada): site/fmini.js
import re, sys, json, base64
src = open(sys.argv[1], encoding="utf8").read()
env = dict(FS_O1=1, FS_O2=2, FS_O3=4, FS_NZ=8, FS_PINK=16, FS_MOSC=32, FS_MFLT=64, FT_GLIDE=1, FT_SQR=2, FT_HP=4, ALLO=7)
fg = [[int(eval(x, {}, env)) for x in m.split(",")] for m in re.findall(r"FGP\(([^)]*)\)", src)]
pre = re.findall(r'\{"([^"]*)",\s*\{([^}]*)\},\s*\{([^}]*)\},\s*(-?\d+),\s*(\d+),\s*FX\(([^)]*)\)', src)
xs = re.findall(r"\{\{([^}]*)\},\s*\{([^}]*)\},\s*\{([^}]*)\},\s*(\d+),\s*\{([^}]*)\},\s*(-?\d+)\}", src[src.index("FMINI_X["):])
cats = re.search(r'#define FMINI_CATS "([A-Z]*)"', src).group(1)
CAT = dict(L="Synth: solos", B="Synth: baixos", U="Synth: plucks", P="Synth: pads", F="Synth: efeitos", K="Synth: teclas")
ints = lambda s: [int(v) for v in s.split(",")]
assert len(fg) == len(pre) == len(xs) == 200, (len(fg), len(pre), len(xs))
out = []
for i in range(200):
    name, e, adsr, fenv, mono, fx = pre[i]
    arp, lfo, fxs, level, mod, octv = xs[i]
    b = bytearray(52)
    b[0:len(fg[i])] = bytes(fg[i])
    b[32:39] = bytes(v & 127 for v in ints(e)[:7])
    b[40:44] = bytes(ints(adsr))
    b[44] = int(mono)
    l = ints(lfo); b[45], b[46] = l[0], l[1]
    b[47] = int(level)
    b[48] = int(octv) & 255
    m = ints(mod); b[49], b[50], b[51] = m[0] & 255, m[1] & 255, m[2] & 255
    out.append(dict(name=name, cat=CAT.get(cats[i], "Synth: outros"), mono=int(mono), coro=int(ints(fx)[1] >= 40), b64=base64.b64encode(bytes(b)).decode()))
open(sys.argv[2], "w", encoding="utf8", newline="\n").write("window.PALCO_FMINI=" + json.dumps(out, ensure_ascii=False) + ";\n")
print(len(out), "timbres do FMini-1;", ", ".join(o["name"] for o in out[:12]), "...")
