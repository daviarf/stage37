// Compara o pacote que o site monta (docs/fwpkg.js) com o que o Python (fm1pkg_make) fez, para o FM-1 (firmware basico, sem banco)
const fs = require('fs'), P = require('../docs/fwpkg.js');
const L = (f) => new Uint8Array(fs.readFileSync(f));
const fw = L('docs/fw/fm1/basico.bin'), ota = L('docs/fw/fm1/ota.bin');
const sdk = { uboot: L('docs/fw/uboot.boot'), cfgTool: L('docs/fw/cfg_tool.bin'), eq: L('docs/fw/eq_cfg_hw.bin') };
const py = L('compara-basico.fwsc');
console.log('python:', py.length, 'B');
for (const prod of ['FM-1_490101', 'FM-1_4901010000']) {
  try {
    const js = P.build(fw, new Uint8Array(0), ota, sdk, prod, 'fm1');
    let diff = 0, first = -1; const n = Math.min(js.length, py.length);
    for (let i = 0; i < n; i++) if (js[i] !== py[i]) { diff++; if (first < 0) first = i; }
    console.log(prod, 'js:', js.length, 'B; diferencas:', diff, 'primeira em', first, js.length === py.length ? 'IGUAL' : 'TAMANHO DIFERENTE');
  } catch (e) { console.log(prod, 'erro:', e.message); }
}
