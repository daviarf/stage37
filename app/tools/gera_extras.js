// SPDX-License-Identifier: GPL-3.0-only
// timbres gravados que ja vem na biblioteca do site, convertidos do GeneralUser GS (S. Christian Collins, uso e redistribuicao livres)
const fs = require('fs'), path = require('path');
const SITE = process.argv[2], SF = process.argv[3];
const B = require(path.join(SITE, 'banco.js'));
const b = fs.readFileSync(SF), sf = B.sf2Parse(b.buffer.slice(b.byteOffset, b.byteOffset + b.length));
if (process.argv[4] === 'lista') { console.log(sf.presets.map((p) => p.name).join(' | ')); process.exit(0); }
const QUER = [ // [trecho do nome no SF2, nome no pad, descricao, categoria, icone, efeito, KB]
  ['Fast Strings', 'STRINGS GRAV', 'Cordas gravadas', 'Strings', 3, B.FX.CHORUS, 70],
  ['Slow Strings', 'STRINGS SLOW', 'Cordas gravadas, lentas', 'Strings', 3, B.FX.CHORUS, 60],
  ['Warm Pad', 'ENSEMBLE', 'Conjunto de cordas', 'Strings', 3, B.FX.CHORUS, 40],
  // aprovados por ele em 16/12, no formato limpo (8 bits por bloco, 32 kHz): [..., KB, dB a mais, formato]
];
const out = [];
for (const [q, name, sub, cat, icon, fx, kb, db, fmt] of QUER) {
  const p = sf.presets.find((x) => x.name.toLowerCase().startsWith(q.toLowerCase())) || sf.presets.find((x) => x.name.toLowerCase().includes(q.toLowerCase()));
  if (!p) { console.log('nao achei', q); continue; }
  const t = B.sf2Convert(sf, p.i, kb, fmt || 0);
  if (db) {                                   // sopros sustentados soam baixo quando so o pico e igualado: sobe o ganho das zonas
    const v = new DataView(t.data.buffer, t.data.byteOffset), n = v.getUint32(0, true), k = Math.pow(10, db / 20);
    for (let i = 0; i < n; i++) v.setFloat32(32 + i * 32 + 20, v.getFloat32(32 + i * 32 + 20, true) * k, true);
  }
  out.push({ name, sub, cat, icon, fx, b64: Buffer.from(t.data).toString('base64') });
  console.log(p.name, '->', name, (t.data.length / 1024).toFixed(1), 'KB,', t.info.length, 'zonas');
}
fs.writeFileSync(path.join(SITE, 'extras.js'), 'window.PALCO_EXTRAS=' + JSON.stringify(out) + ';\n');
