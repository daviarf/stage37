// confere que o montador do site (fwpkg.js) escreve o mesmo pacote que o original em Python, byte a byte
const fs = require('fs'), path = require('path'), { execFileSync } = require('child_process');
const R = path.resolve(__dirname, '..'), SITE = process.argv[2];
const F = require(path.join(SITE, 'fwpkg.js'));
const rd = (p) => new Uint8Array(fs.readFileSync(p));
const sdk = { uboot: rd(R + '/toolchain/ac79-sdk/cpu/wl82/tools/uboot.boot'), cfgTool: rd(R + '/toolchain/ac79-sdk/cpu/wl82/tools/cfg_tool.bin'), eq: rd(R + '/toolchain/ac79-sdk/cpu/wl82/tools/cfg/eq_cfg_hw.bin') };
let bad = 0;
for (const [v, bank] of [['sem-rhodes', 'sim/banco.plb'], ['basico', 'sim/banco_t3.plb'], ['completo', 'sim/banco_t3.plb'], ['sem-orgao', 'sim/banco_t3.plb']]) {
  const ref = path.join(R, 'sim/ref_' + v + '.fwsc');
  execFileSync(path.join(R, 'venv/Scripts/python.exe'), [path.join(R, 'sim/testa_fwpkg.py'), v, path.join(R, bank), ref]);
  const a = rd(ref), b = F.build(rd(R + '/app/build/variantes/' + v + '.bin'), rd(path.join(R, bank)), rd(R + '/app/build/variantes/ota.bin'), sdk, 'SMK-37 Pro_490101');
  let d = a.length === b.length ? -1 : Math.min(a.length, b.length);
  for (let i = 0; d < 0 && i < a.length; i++) if (a[i] !== b[i]) d = i;
  console.log(v, a.length, 'bytes', d < 0 && a.length === b.length ? 'IGUAL' : 'DIFERENTE em ' + d);
  bad += !(d < 0 && a.length === b.length);
}
try { F.appWithBank(rd(R + '/app/build/variantes/completo.bin'), rd(R + '/sim/banco.plb')); console.log('ERRO: devia recusar'); bad++; } catch (e) { console.log('recusa banco grande demais:', e.message); }
process.exit(bad);
