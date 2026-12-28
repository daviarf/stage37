/* SPDX-License-Identifier: GPL-3.0-only */
/* A pagina: os 8 pads, a biblioteca, a importacao e o teclado para tocar. */
(function () {
  'use strict';
  const B = window.Banco, M = window.Motor, $ = (id) => document.getElementById(id);
  /* o modelo do teclado: cada um tem o seu firmware (fw/<pasta>/), a sua identidade no pacote e o seu espaco.
   * Pro, Elite e MKE-P37 sao a mesma placa com nomes diferentes. (O FM-1 e outra placa; o porte dele esta guardado,
   * fora do site, ate ser redesenhado.) */
  const MODELOS = {
    pro: { nome: 'SMK-37 Pro', curto: 'SMK-37', prod: 'SMK-37 Pro_490101', dir: '', board: 'smk37', max: B.BANK_MAX },
    elite: { nome: 'SMK-37 Elite', curto: 'SMK-37', prod: 'SMK-37 Elite_490101', dir: 'elite/', board: 'smk37', max: B.BANK_MAX },
    /* FM-1: 565 KB de espaco do app (0x8DFBC) menos o firmware basico (195620 B) menos uma folga */
    fm1: { nome: 'FM-1', curto: 'FM-1', prod: 'FM-1_4901010000', dir: 'fm1/', board: 'fm1', max: 376 * 1024 },
    mke: { nome: 'MKE-P37', curto: 'MKE-P37', prod: 'MKE-P37_490101', dir: 'mke/', board: 'smk37', max: B.BANK_MAX },
  };
  let modelo = 'pro';
  try { const m = localStorage.getItem('stage37.modelo'); if (MODELOS[m]) modelo = m; } catch (e) { /* sem memoria: fica o Pro */ }
  const MD = () => MODELOS[modelo], bmax = () => MD().max;
  const piano = window.PIANO_B64 ? Uint8Array.from(atob(window.PIANO_B64), (c) => c.charCodeAt(0)) : null;
  const leve = window.PIANO_LEVE_B64 ? Uint8Array.from(atob(window.PIANO_LEVE_B64), (c) => c.charCodeAt(0)) : null;
  const lib = B.library(piano, window.PALCO_FMINI, leve);
  for (const e of window.PALCO_EXTRAS || [])     /* timbres gravados, ja convertidos (GeneralUser GS) */
    lib.push({ id: e.name, cat: e.cat, name: e.name, sub: e.sub, type: B.T.SAMPLE, icon: e.icon, fx: e.fx, data: Uint8Array.from(atob(e.b64), (c) => c.charCodeAt(0)) });
  const pads = B.PADRAO.map((n) => lib.find((t) => t.name === n) || null);
  const FXN = ['Sem efeito', 'Chorus', 'Tremolo', 'Leslie', 'Abertura do estéreo', 'Ambiência', 'Shimmer'], FXD = [50, 45, 35, 0, 50, 60, 60];
  let sel = 0, cam = -1, ouvindo = null, sf2 = null, sf2nome = '', volP = 85, wPitch = 0, wMod = 0, ia = 0, ic = -1, noMotor = null, modoCtl = false, catAberta = null;
  let ctl = B.ctlPadrao();
  const cores = [0, 0, 0, 0, 0, 0, 0, 0];             /* a cor da luz de cada pad de timbre (B.CORES) */
  /* o Rhodes e o orgao trazem a sua peca do motor: o primeiro de cada um paga por ela, os outros nao */
  const custo = (t) => { const pr = pads.find((p) => p && p.type === t.type); return t.data.length + (B.MOTOR[t.type] && (!pr || pr === t) ? B.MOTOR[t.type] : 0); };
  const kb = (t) => { const n = custo(t); return n < 1024 ? 'menos de 1 KB' : (n / 1024 < 10 ? (n / 1024).toFixed(1) : Math.round(n / 1024)) + ' KB'; };

  function msg(t, ms = 3500) {
    const m = $('msg');
    m.textContent = t;
    m.style.display = 'block';
    clearTimeout(msg.t);
    msg.t = setTimeout(() => { m.style.display = 'none'; }, ms);
  }
  /* o motor recebe um banco de dois timbres: o que esta sendo tocado e a camada */
  function carregar() {
    const a = ouvindo || pads[sel], c = !ouvindo && cam >= 0 && cam !== sel ? pads[cam] : null;
    if (!a) { M.send('alloff'); return; }
    $('fxnome').textContent = FXN[a.fx];
    $('c_fx').value = FXD[a.fx];
    $('c_tone').value = a.tone >= 0 ? a.tone : 50;     /* o padrao de fabrica do timbre, como no teclado */
    $('c_tone2').value = c && c.tone >= 0 ? c.tone : 50;
    $('c_rev').value = a.rev >= 0 ? a.rev : 30;
    if (c) $('c_rev2').value = c.rev >= 0 ? c.rev : 30;
    $('l_tone2').style.display = c ? '' : 'none';
    $('l_rel').style.display = a.type === B.T.PIANO || (c && c.type === B.T.PIANO) ? '' : 'none';
    /* o motor recebe os 8 pads de uma vez; trocar de timbre ou de layer so muda as partes, e as notas que estao soando nao cortam.
     * So recarrega (e ai corta) quando o conteudo dos pads muda ou ao ouvir um timbre da biblioteca. */
    const lista = ouvindo ? [a, null, null, null, null, null, null, null] : pads.slice();
    ia = ouvindo ? 0 : sel; ic = c ? cam : -1;
    const cmds = [['part', 0, ia], ['part', 1, c ? ic : 255], ['fx', ia, FXD[a.fx] / 100], ['tone', ia, 0.5], ['level', 0, Math.pow(volP / 100, 2)], ['level', 1, Math.pow($('c_cam').value / 100, 2)],
      ['release', $('c_rel').value / 100], ['reverb2', 0, $('c_rev').value / 100], ['reverb2', 1, $('c_rev2').value / 100], ['leslie', +$('c_les').value]];
    if (c) cmds.push(['fx', ic, FXD[c.fx] / 100], ['tone', ic, 0.5]);
    if (!M.node) noMotor = null;                 /* som desligado: nada chegou ao motor */
    if (noMotor && lista.every((t, i) => t === noMotor[i])) cmds.forEach((m) => M.send(...m));
    else { noMotor = M.node ? lista : null; M.bank(B.buildBank(lista), cmds.concat([['oct', 0, +$('c_oct').value], ['oct', 1, +$('c_oct').value]])); }
  }
  function desenha() {
    const P = $('pads');
    P.innerHTML = '';
    pads.forEach((t, i) => {
      const d = document.createElement('div');
      d.className = 'pad' + (i === sel && !ouvindo ? ' sel' : '') + (i === cam ? ' cam' : '') + (t ? '' : ' vazio');
      d.innerHTML = `<div class="n">PAD ${i + 1}</div><div class="nome">${t ? t.name : 'livre'}</div><div class="tipo">${t ? B.TIPO[t.type] + ' · ' + kb(t) : 'não gasta memória'}</div>`;
      if (t) {
        const x = document.createElement('button');
        x.className = 'x'; x.textContent = '×'; x.title = 'Tirar do pad';
        x.onclick = (e) => { e.stopPropagation(); pads[i] = null; if (cam === i) cam = -1; tudo(); };
        d.appendChild(x);
      }
      d.onclick = () => { sel = i; ouvindo = null; tudo(); };
      P.appendChild(d);
    });
    const n = B.sizeOf(pads), pc = n / bmax() * 100;
    $('uso').style.width = Math.min(100, pc) + '%';
    $('uso').className = pc > 100 ? 'cheio' : '';
    $('usotxt').textContent = `Espaço usado: ${Math.round(n / 1024)} de ${Math.round(bmax() / 1024)} KB` + (pc > 100 ? ' — não cabe, tire ou diminua um timbre' : '') + (pads.some((p) => p && p.type === 2) ? ' · Rhodes: 150 KB, uma vez só' : '') + (pads.some((p) => p && p.type === 4) ? ' · órgão com Leslie: 65 KB, uma vez só' : '');
    $('baixar').disabled = pc > 100;
    if (typeof medeSf2 === 'function') medeSf2();
    if (typeof smk === 'function') smk();
    const C = $('camada');
    C.innerHTML = '<option value="-1">nenhuma</option>' + pads.map((t, i) => (t && i !== sel ? `<option value="${i}"${i === cam ? ' selected' : ''}>Pad ${i + 1}: ${t.name}</option>` : '')).join('');
    const L = $('lib');
    L.innerHTML = '';
    /* so as categorias, em caixinhas; clicar numa abre os timbres dela logo abaixo (uma por vez) */
    const cats = [...new Set(lib.map((t) => t.cat))].sort((a, b) => (a === 'Seus timbres') - (b === 'Seus timbres'));
    const cx = document.createElement('div');
    cx.className = 'cats';
    for (const c of cats) {
      const h = document.createElement('button');
      h.className = 'catb' + (c === catAberta ? ' on' : '');
      h.innerHTML = `<b>${c}</b><span>${((n) => n + (n === 1 ? " timbre" : " timbres"))(lib.filter((x) => x.cat === c).length)}</span>`;
      h.onclick = () => { catAberta = catAberta === c ? null : c; desenha(); };
      cx.appendChild(h);
    }
    L.appendChild(cx);
    if (cats.includes(catAberta)) {
      const g = document.createElement('div');
      g.className = 'lib';
      for (const t of lib.filter((x) => x.cat === catAberta)) {
        const d = document.createElement('div');
        d.className = 'item' + (ouvindo === t ? ' on' : '');
        d.title = 'Clique para tocar este timbre nas teclas, antes de pôr num pad';
        d.innerHTML = `<b>${t.name}</b><span>${t.sub || ''} · ${kb(t)}</span>`;
        d.onclick = (ev) => { if (!ev.target.closest('button')) escolher(t); };
        const bt = document.createElement('div'), p = document.createElement('button');
        bt.className = 'bt';
        p.className = 'mini'; p.textContent = `Pôr no pad ${sel + 1}`;
        p.onclick = () => { pads[sel] = t; ouvindo = null; tudo(); msg(`${t.name} está no pad ${sel + 1}`); };
        bt.append(p);
        d.appendChild(bt);
        g.appendChild(d);
      }
      L.appendChild(g);
    }
  }
  function tudo() { desenha(); carregar(); controles(); }
  async function ligar() {
    await M.start();
    estado();
    carregar();
  }
  /* o que o botao do topo diz: qual teclado MIDI esta tocando o site (o SMK-37 ou outro controlador) */
  function estado() {
    $('ligar').textContent = midiNome ? 'Teclado conectado' : 'Conectar teclado';
    $('ligar').classList.toggle('forte', !midiNome);
    $('status').innerHTML = midiNome ? `Tocando com <b>${midiNome}</b>` : midiPediu ? 'Nenhum teclado MIDI encontrado: ligue o cabo USB, ou toque com o mouse' : M.node ? 'Toque com o mouse, ou conecte o seu teclado' : 'Nenhum teclado conectado';
  }
  /* clicar no timbre da biblioteca: ele passa a tocar nas teclas (sem demonstracao), ate clicar num pad */
  async function escolher(t) {
    await ligar();
    ouvindo = t;
    tudo();
  }

  /* ---------------------------------------------------------------- teclado */
  const LO = 48, HI = 84, held = new Set();
  let midiNome = '', midiPediu = false;
  function nota(n, on, v = 96) {
    if (on === held.has(n)) return;
    if (on) held.add(n); else held.delete(n);
    if (!M.node) { if (on) ligar().then(() => M.send('on', n, v)); return; }
    M.send(on ? 'on' : 'off', n, v);
    const k = document.querySelector(`#tecl [data-n="${n}"]`);
    if (k) k.classList.toggle('on', on);
  }
  function teclado() {
    const T = $('tecl'), br = [];
    for (let n = LO; n <= HI; n++) if (![1, 3, 6, 8, 10].includes(n % 12)) br.push(n);
    const w = 100 / br.length;
    br.forEach((n, i) => {
      const k = document.createElement('div');
      k.className = 'w'; k.dataset.n = n; k.style.left = i * w + '%'; k.style.width = w + '%';
      T.appendChild(k);
      if ([0, 2, 5, 7, 9].includes(n % 12) && n < HI) {
        const p = document.createElement('div');
        p.className = 'b'; p.dataset.n = n + 1; p.style.left = (i + 0.68) * w + '%'; p.style.width = w * 0.64 + '%';
        T.appendChild(p);
      }
    });
    let cur = null;
    const at = (e) => { const el = document.elementFromPoint(e.clientX, e.clientY); return el && el.dataset.n ? +el.dataset.n : null; };
    const move = (e) => { const n = at(e); if (n !== cur) { if (cur !== null) nota(cur, false); cur = n; if (n !== null) nota(n, true); } };
    T.onpointerdown = (e) => { T.setPointerCapture(e.pointerId); move(e); };
    T.onpointermove = (e) => { if (e.buttons) move(e); };
    T.onpointerup = T.onpointercancel = () => { if (cur !== null) nota(cur, false); cur = null; };
    const PC = 'awsedftgyhujkolp;';
    const key = (e, on) => {
      if (e.repeat || e.ctrlKey || e.metaKey || e.altKey || /INPUT|SELECT|TEXTAREA/.test(e.target.tagName)) return;
      const i = PC.indexOf(e.key.toLowerCase());
      if (i >= 0) { nota(60 + i, on); e.preventDefault(); }
    };
    addEventListener('keydown', (e) => key(e, true));
    addEventListener('keyup', (e) => key(e, false));
  }
  function midi() {
    if (!navigator.requestMIDIAccess) { $('status').textContent = 'Este navegador não fala com teclados MIDI: use o Chrome ou o Edge. Dá para tocar com o mouse.'; return; }
    navigator.requestMIDIAccess().then((acc) => {
      midiPediu = true;
      const liga = () => {
        midiNome = '';
        for (const i of acc.inputs.values()) {
          midiNome = midiNome ? midiNome + ', ' + i.name : i.name;
          i.onmidimessage = (e) => {
            const [s, a, b] = e.data, c = s & 0xF0;
            if (c === 0x90 && b) nota(a, true, b);
            else if (c === 0x80 || c === 0x90) nota(a, false);
            else if (c === 0xB0 && a === 64) M.send('sus', b >= 64 ? 1 : 0);
            else if (c === 0xB0 && a === 1) { wMod = b / 127; M.send('mod', wMod); rodas(); }
            else if (c === 0xB0 && (a === 7 || a === 11)) poe(null, b / 127);                      /* volume / expressao */
            else if (c === 0xB0 && a === 74) poe('c_tone', b / 127);                               /* brilho (cutoff) */
            else if (c === 0xB0 && a === 91) poe('c_rev', b / 127);                                /* reverb */
            else if (c === 0xB0 && a === 123) { for (let n = 0; n < 128; n++) nota(n, false); }    /* todas as notas desligadas */
            else if (c === 0xC0 && !modoCtl && a < 8 && pads[a]) { sel = a; if (cam === a) cam = -1; ouvindo = null; tudo(); }   /* program change: troca o timbre (1 a 8) */
            else if (c === 0xE0) { wPitch = ((a | b << 7) - 8192) / 8192; M.send('bend', wPitch * 2); rodas(); }
          };
        }
        estado();
      };
      acc.onstatechange = liga;
      liga();
    }, () => { $('status').textContent = 'O navegador não deixou usar MIDI: permita no cadeado ao lado do endereço.'; });
  }

  /* ---------------------------------------------------------------- o SMK-37 desenhado */
  /* mesmos comandos do firmware (app.c): pads de cima = timbre, de baixo = camada; K1 brilho, K2 efeito, K3 reverb, K4 volume da camada;
   * faders = volume, camada, reverb, brilho; NOTE REPEAT = Leslie. Botoes e faders so mexem nos controles que a pagina ja tinha. */
  const KN = [['c_tone', 'Cutoff 1'], ['c_tone2', 'Cutoff layer'], ['c_rel', 'Release'], ['c_fx', 'Efeito'], [null, 'Reverb sala'], [null, 'Toque'], [null, 'Tom'], [null, 'Master']];
  const FD = [[null, 'Vol. 1'], ['c_cam', 'Vol. layer'], ['c_rev', 'Rev. 1'], ['c_rev2', 'Rev. layer']];
  const BT = ['ARP', 'NOTE REPEAT', 'SCALE', 'CHORD', 'GLOBE', 'BT', 'PLAY', 'STOP', 'REC', 'SEQ', 'SEQ PLAY', 'SEQ REC'];
  const val = (id) => (id ? +$(id).value : volP) / 100;
  const poe = (id, v) => {
    v = Math.round(Math.max(0, Math.min(1, v)) * 100);
    if (!id) { volP = v; M.send('level', 0, Math.pow(v / 100, 2)); } else { $(id).value = v; $(id).dispatchEvent(new Event('input')); }
    controles();
  };
  function arrasta(el, pega, poeV, solta) {         /* arrastar para cima aumenta */
    let y0 = 0, v0 = 0;
    el.onpointerdown = (e) => { el.setPointerCapture(e.pointerId); y0 = e.clientY; v0 = pega(); e.preventDefault(); };
    el.onpointermove = (e) => { if (e.buttons && el.hasPointerCapture(e.pointerId)) poeV(v0 + (y0 - e.clientY) / 90); };
    el.onpointerup = el.onpointercancel = () => { if (solta) solta(); };
  }
  function rodas() {
    $('r_pitch').firstChild.style.top = (50 - wPitch * 42) + '%';
    $('r_mod').firstChild.style.top = (92 - wMod * 84) + '%';
  }
  function controles() {
    if (modoCtl) return;                          /* no modo controlador o desenho mostra os CC */
    const a = ouvindo || pads[sel], c = !ouvindo && cam >= 0 && cam !== sel ? pads[cam] : null;
    const age = [!!a, !!c, !!a && (a.type === B.T.PIANO || (!!c && c.type === B.T.PIANO)), !!a && a.fx > 0];
    document.querySelectorAll('#knobs .kn').forEach((k, i) => {
      if (!KN[i][0]) return;
      k.firstChild.style.transform = `rotate(${val(KN[i][0]) * 270 - 135}deg)`;
      k.classList.toggle('morto', !age[i]);
      if (i === 3) k.lastChild.textContent = a && a.fx > 0 ? FXN[a.fx].split(' ')[0] : 'Efeito';
    });
    document.querySelectorAll('#faders .fd').forEach((f, i) => { f.querySelector('i').style.top = (100 - val(FD[i][0]) * 100) + '%'; });
    const b = document.querySelectorAll('#botoes button')[1];
    if (b) b.classList.toggle('on', $('c_les').value === '1');
  }
  /* FM-1: a camada se escolhe numa lista (no aparelho, pelo botao ALGORITHM) */
  function fmcamera() {
    const c = $('fmcam'); if (!c) return;
    c.innerHTML = '<option value="-1">sem camada</option>' + pads.map((t, i) => (t && i !== sel ? `<option value="${i}">${i + 1} · ${t.name}</option>` : '')).join('');
    c.value = cam >= 0 && cam !== sel && pads[cam] ? String(cam) : '-1';
    c.onchange = () => { cam = +c.value; ouvindo = null; tudo(); };
  }
  function smk() {
    const D = $('dpads');
    if (!D.children.length) {                        /* monta uma vez */
      for (let i = 0; i < 16; i++) {
        const d = document.createElement('div'), s = i & 7;
        d.className = 'dp' + (i < 8 ? '' : ' baixo');
        d.onclick = (e) => {
          if (modoCtl) { const el = document.querySelector(`#ctl_p .it:nth-child(${i + 1}) input`); if (el) el.focus(); return; }
          if (e.target.tagName === 'EM') { pads[s] = null; if (cam === s) cam = -1; tudo(); return; }
          if (i < 8) { sel = s; if (cam === s) cam = -1; ouvindo = null; tudo(); } else if (pads[s] && s !== sel) { cam = cam === s ? -1 : s; ouvindo = null; tudo(); } else if (s === sel) msg('O layer precisa ser um timbre diferente do principal.');
        };
        D.appendChild(d);
      }
      KN.forEach(([id, nome]) => {
        const k = document.createElement('div');
        k.className = 'kn' + (id ? '' : ' morto'); k.innerHTML = `<u></u><div class="rot">${nome}</div>`;
        if (id) arrasta(k, () => val(id), (v) => poe(id, v));
        $('knobs').appendChild(k);
      });
      FD.forEach(([id, nome]) => {
        const f = document.createElement('div');
        f.className = 'fd'; f.innerHTML = `<div class="rot">${nome}</div><u><i></i></u>`;
        arrasta(f, () => val(id), (v) => poe(id, v));
        $('faders').appendChild(f);
      });
      BT.forEach((n, i) => {
        const b = document.createElement('button');
        b.textContent = n;
        b.onclick = () => {
          if (i === 1) { $('c_les').value = $('c_les').value === '1' ? '0' : '1'; $('c_les').dispatchEvent(new Event('change')); controles(); msg('Leslie do órgão: ' + ($('c_les').value === '1' ? 'rápido' : 'lento')); }
          else if (i === 4) { location.hash = modoCtl ? '#timbres' : '#controlador'; }   /* GLOBE: a aba troca o modo */
          else msg('Este botão ainda não tem função no firmware.');
        };
        $('botoes').appendChild(b);
      });
      ['KNOB BANK', 'FADER BANK', '<', '>', 'OCTAVE −', 'OCTAVE +'].forEach((n, i) => {
        const b = document.createElement('button');
        b.textContent = n;
        b.onclick = () => {
          if (i >= 4) {
            const o = $('c_oct'), k = Math.max(0, Math.min(o.options.length - 1, o.selectedIndex + (i === 5 ? 1 : -1)));
            if (k !== o.selectedIndex) { o.selectedIndex = k; o.dispatchEvent(new Event('change')); }
            smk();
          } else if (i >= 2) msg('No teclado, as setas escolhem de qual timbre (o principal ou o layer) o knob 4 ajusta o efeito.', 5000);
          else msg('Este botão ainda não tem função no firmware.');
        };
        $('botoes2').appendChild(b);
      });
      painelCtl();
      arrasta($('r_pitch'), () => wPitch / 2 + 0.5, (v) => { wPitch = Math.max(-1, Math.min(1, v * 2 - 1)); M.send('bend', wPitch * 2); rodas(); }, () => { wPitch = 0; M.send('bend', 0); rodas(); });
      arrasta($('r_mod'), () => wMod, (v) => { wMod = Math.max(0, Math.min(1, v)); M.send('mod', wMod); rodas(); });
      ['c_tone', 'c_tone2', 'c_rel', 'c_fx', 'c_rev', 'c_rev2', 'c_cam'].forEach((id) => $(id).addEventListener('input', controles));
      $('c_les').addEventListener('change', controles);
      rodas();
    }
    $('smk').classList.toggle('ctrl', modoCtl);
    $('corpad').style.display = modoCtl ? 'none' : '';
    $('ctlpanel').classList.toggle('on', modoCtl);
    document.querySelectorAll('#botoes button')[4].classList.toggle('on', modoCtl);
    const oit = +$('c_oct').value / 12;
    if (modoCtl) {
      [...D.children].forEach((d, i) => {
        const p = ctl.pads[i];
        d.className = 'dp' + (i < 8 ? '' : ' baixo');
        d.style.boxShadow = 'inset 0 -5px 0 ' + B.CORES[p.cor | 0][1];
        d.innerHTML = `${i + 1}<small>${p.mode === 3 ? 'PC ' + (p.num + 1) : p.mode ? 'CC ' + p.num : 'Note ' + p.num}</small><small>${['', 'Momentary', 'Toggle', (p.msb >= 0 || p.lsb >= 0 ? 'bank ' + (p.msb >= 0 ? p.msb : '–') + '/' + (p.lsb >= 0 ? p.lsb : '–') : 'Program')][p.mode]} ch ${p.ch + 1}</small>`;
        d.title = 'Edite no painel abaixo do teclado';
      });
      document.querySelectorAll('#knobs .kn').forEach((k, i) => { k.lastChild.textContent = i === 4 ? 'Volume' : 'CC ' + ctl.knobs[i].cc; k.classList.toggle('morto', false); });
      document.querySelectorAll('#faders .fd').forEach((f, i) => { f.firstChild.textContent = 'CC ' + ctl.faders[i].cc; });
      $('visor').innerHTML = '<b>STAGE 37</b><strong style="font-size:13px">CONTROLADOR</strong><span>MIDI por USB</span><span>teclas no canal 1</span><span>GLOBE volta aos timbres</span>';
      return;
    }
    document.querySelectorAll('#knobs .kn').forEach((k, i) => { k.lastChild.textContent = KN[i][1]; k.classList.toggle('morto', !KN[i][0]); });
    fmcamera();
    document.querySelectorAll('#faders .fd').forEach((f, i) => { f.firstChild.textContent = FD[i][1]; });
    [...D.children].forEach((d, i) => {
      const s = i & 7, t = pads[s], top = i < 8;
      d.className = 'dp' + (top ? '' : ' baixo') + (t ? ' tem' : '') + (!ouvindo && (top ? sel === s : cam === s && cam !== sel) ? ' on' : '');
      d.style.boxShadow = t ? 'inset 0 -5px 0 ' + B.CORES[cores[s]][1] + (d.className.includes(' on') ? ', 0 0 14px ' + B.CORES[cores[s]][1] : '') : '';
      d.innerHTML = `${s + 1}<small>${top ? (t ? t.name : 'livre') : (t ? 'layer' : '')}</small>` + (top && t ? `<small>${custo(t) < 1024 ? '< 1 KB' : kb(t)}</small><em title="Tirar do pad">×</em>` : '');
      d.title = top ? 'Timbre do pad ' + (s + 1) : 'Layer: soma este timbre ao principal';
    });
    $('corpad').innerHTML = pads[sel] ? `<span class="sub">Cor da luz do pad ${sel + 1}:</span>` + B.CORES.map((k, j) => `<button class="cor${cores[sel] === j ? ' on' : ''}" data-c="${j}" title="${k[0]}" style="background:${k[1]}"></button>`).join('') : '';
    const a = ouvindo || pads[sel], c = !ouvindo && cam >= 0 && cam !== sel ? pads[cam] : null;
    $('visor').innerHTML = `<b>STAGE 37</b><strong>${a ? a.name : 'livre'}</strong><span>${ouvindo ? 'da biblioteca · toque nas teclas' : 'pad ' + (sel + 1) + (a ? ' · ' + B.TIPO[a.type] : '')}</span>` +
      `<span>${c ? '+ ' + c.name : 'sem layer'}</span><span>${a ? FXN[a.fx] : ''}${oit ? ' \u00B7 oitava ' + (oit > 0 ? '+' : '') + oit : ''}</span>`;
    controles();
  }

  /* o painel do modo controlador: cada controle, o que manda */
  function painelCtl() {
    const num = (v, f, max = 127) => `<input type="number" min="${max === 16 ? 1 : 0}" max="${max}" value="${v}" data-f="${f}">`;
    const canal = (c) => `<span class="sub">ch</span>${num(c + 1, 'ch', 16)}`;
    $('ctl_p').innerHTML = ctl.pads.map((p, i) => `<div class="it" data-g="pads" data-i="${i}"><b>Pad ${i + 1}</b><select data-f="mode"><option value="0">Note</option><option value="1">CC Momentary</option><option value="2">CC Toggle</option><option value="3">Program Change</option></select>${num(p.mode === 3 ? p.num + 1 : p.num, 'num', p.mode === 3 ? 128 : 127)}${canal(p.ch)}` +
      (p.mode === 3 ? `<span class="par"><span class="sub">MSB</span><input type="number" min="0" max="127" placeholder="–" value="${p.msb >= 0 ? p.msb : ''}" data-f="msb"></span><span class="par"><span class="sub">LSB</span><input type="number" min="0" max="127" placeholder="–" value="${p.lsb >= 0 ? p.lsb : ''}" data-f="lsb"></span>` : '') +
      `<select data-f="cor" class="cor" style="background:${B.CORES[p.cor | 0][1]}">${B.CORES.map((c, j) => `<option value="${j}">${c[0]}</option>`).join('')}</select></div>`).join('');
    ctl.pads.forEach((p, i) => { const s = $('ctl_p').children[i].querySelectorAll('select'); s[0].value = p.mode; s[1].value = p.cor | 0; });
    $('ctl_k').innerHTML = ctl.knobs.map((k, i) => (i === 4 ? '' : `<div class="it" data-g="knobs" data-i="${i}"><b>Knob ${i + 1}</b><span class="sub">CC</span>${num(k.cc, 'cc')}${canal(k.ch)}</div>`)).join('');
    $('ctl_f').innerHTML = ctl.faders.map((k, i) => `<div class="it" data-g="faders" data-i="${i}"><b>Fader ${i + 1}</b><span class="sub">CC</span>${num(k.cc, 'cc')}${canal(k.ch)}</div>`).join('');
  }
  $('ctlpanel').addEventListener('change', (e) => {
    const it = e.target.closest('.it'), f = e.target.dataset.f;
    if (!it || !f) return;
    const o = ctl[it.dataset.g][+it.dataset.i];
    let v = Math.round(+e.target.value) || 0;
    if (f === 'ch') { v = Math.max(1, Math.min(16, v)); o.ch = v - 1; } else if (f === 'mode') { o.mode = v; painelCtl(); smk(); return; } else if (f === 'cor') { o.cor = v; painelCtl(); smk(); return; }
    else if (f === 'msb' || f === 'lsb') { if (e.target.value === '') { o[f] = -1; smk(); return; } v = Math.max(0, Math.min(127, v)); o[f] = v; }   /* vazio: nao manda */
    else if (f === 'num' && o.mode === 3) { v = Math.max(1, Math.min(128, v)); o.num = v - 1; }                 /* programa 1..128 na tela */
    else { v = Math.max(0, Math.min(127, v)); o[f] = v; }
    e.target.value = v;
    smk();
  });
  $('corpad').onclick = (e) => { const b = e.target.closest('button.cor'); if (b) { cores[sel] = +b.dataset.c; smk(); } };
  $('ctlpad').onclick = () => { ctl = B.ctlPadrao(); painelCtl(); smk(); msg('Mapa do controlador de volta ao padrão.'); };

  /* ---------------------------------------------------------------- importar */
  const novo = (t) => { lib.push(t); catAberta = t.cat; return t; };   /* o que chega de fora ja aparece aberto */
  const depois = (fn) => setTimeout(fn, 30);           /* deixa a mensagem aparecer antes da conta pesada */
  $('f_syx').onchange = async (e) => {
    const f = e.target.files[0];
    if (!f) return;
    const v = B.syxParse(await f.arrayBuffer());
    if (!v.length) { msg('Não achei timbres de DX7 neste arquivo.'); return; }
    v.forEach((t) => { t.cat = 'Seus timbres'; novo(t); });
    desenha();
    msg(`${v.length} timbres de DX7 entraram em "Seus timbres".`);
  };
  function listaSf2() {
    const q = $('sf2busca').value.toLowerCase(), L = $('sf2lista');
    L.innerHTML = sf2.presets.filter((p) => p.name.toLowerCase().includes(q)).map((p) => `<option value="${p.i}">${String(p.bank).padStart(3, '0')}:${String(p.preset).padStart(3, '0')}  ${p.name}</option>`).join('');
  }
  $('f_sf2').onchange = async (e) => {
    const f = e.target.files[0];
    if (!f) return;
    msg('Lendo o SF2…', 60000);
    try {
      sf2 = B.sf2Parse(await f.arrayBuffer());
      sf2nome = f.name;
      $('sf2box').style.display = 'block';
      medeSf2();
      listaSf2();
      msg(`${sf2.presets.length} timbres em ${f.name}. Escolha um e clique em Converter.`);
    } catch (err) { msg('Não consegui ler: ' + err.message, 6000); }
  };
  $('sf2busca').oninput = listaSf2;
  /* medidor: o que os 8 pads ja ocupam (verde) mais o timbre que vai ser convertido (branco) dentro da memoria do teclado */
  function medeSf2() {
    const usado = B.sizeOf(pads), novoKb = +$('sf2kb').value, tot = bmax(), sobra = tot - usado - novoKb * 1024, cheio = sobra < 0;
    $('sf2kbt').textContent = novoKb + ' KB';
    $('sf2uso').style.width = Math.min(100, usado / tot * 100) + '%';
    $('sf2novo').style.width = Math.max(0, Math.min(100 - usado / tot * 100, novoKb * 1024 / tot * 100)) + '%';
    $('sf2novo').className = cheio ? 'cheio' : '';
    $('sf2mem').innerHTML = `Memória do teclado: ${Math.round(tot / 1024)} KB · seus pads usam ${Math.round(usado / 1024)} KB · este timbre ${novoKb} KB · ` +
      (cheio ? `<b style="color:var(--alerta)">passa ${Math.round(-sobra / 1024)} KB: diminua o tamanho ou tire um timbre de um pad</b>` : `<b>sobram ${Math.round(sobra / 1024)} KB</b>`);
    document.querySelectorAll('#sf2tam button').forEach((b) => b.classList.toggle('on', +b.dataset.kb === novoKb));
  }
  $('sf2kb').oninput = medeSf2;
  $('sf2max').onclick = () => {                 /* o maior tamanho que cabe com os pads de agora (o controle vai de 20 a 415, de 5 em 5) */
    const livre = Math.floor((bmax() - B.sizeOf(pads)) / 1024 / 5) * 5 - 5;
    if (livre < 20) { msg('Não sobra espaço: tire um timbre de um pad (o × no canto) para abrir memória.', 6000); return; }
    $('sf2kb').value = Math.min(415, livre);
    medeSf2();
  };
  document.querySelectorAll('#sf2tam button').forEach((b) => { b.onclick = () => { $('sf2kb').value = b.dataset.kb; medeSf2(); }; });
  $('aukb').oninput = () => { $('aukbt').textContent = $('aukb').value + ' KB'; };
  $('sf2conv').onclick = () => {
    const i = +$('sf2lista').value;
    if (!sf2 || !$('sf2lista').value) { msg('Escolha um timbre da lista.'); return; }
    msg('Convertendo…', 60000);
    depois(() => {
      try {
        const t = novo(B.sf2Convert(sf2, i, +$('sf2kb').value, 2));
        const z = t.info;
        msg(`${t.name}: ${kb(t)}, ${z.length} ${z.length > 1 ? 'regiões' : 'região'} (${[...new Set(z.map((x) => x.kind))].join(', ')}). Ouça antes de pôr no pad.`, 7000);
        escolher(t);
      } catch (err) { msg('Não deu para converter: ' + err.message, 6000); }
    });
  };
  $('f_au').onchange = async (e) => {
    const f = e.target.files[0];
    if (!f) return;
    msg('Convertendo…', 60000);
    try {
      const ctx = new (window.OfflineAudioContext || window.webkitOfflineAudioContext)(1, 44100, 44100), a = await ctx.decodeAudioData(await f.arrayBuffer());
      const pcm = new Float32Array(a.length);
      for (let c = 0; c < a.numberOfChannels; c++) { const d = a.getChannelData(c); for (let i = 0; i < a.length; i++) pcm[i] += d[i] / a.numberOfChannels; }
      let i0 = 0, pk = 0;
      for (let i = 0; i < pcm.length; i++) pk = Math.max(pk, Math.abs(pcm[i]));
      while (i0 < pcm.length && Math.abs(pcm[i0]) < pk * 0.02) i0++;        /* tira o silencio do comeco */
      const t = novo(B.audioToTimbre(pcm.subarray(Math.max(0, i0 - 32)), a.sampleRate, f.name.replace(/\.[^.]+$/, ''), +$('aukb').value));
      msg(`${t.name}: ${kb(t)}, nota ${['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'][t.info[0].root % 12]}${Math.floor(t.info[0].root / 12) - 1}, ${t.info[0].kind}.`, 7000);
      escolher(t);
    } catch (err) { msg('Não consegui abrir este áudio: ' + err.message, 6000); }
  };

  /* ---------------------------------------------------------------- controles e download */
  $('ligar').onclick = async () => { await ligar(); midi(); };
  $('camada').onchange = (e) => { cam = +e.target.value; ouvindo = null; tudo(); };
  $('c_tone').oninput = (e) => M.send('tone', ia, e.target.value / 100);
  $('c_tone2').oninput = (e) => { if (ic >= 0) M.send('tone', ic, e.target.value / 100); };
  $('c_fx').oninput = (e) => M.send('fx', ia, e.target.value / 100);
  $('c_rev').oninput = (e) => M.send('reverb2', 0, e.target.value / 100);
  $('c_rel').oninput = (e) => M.send('release', e.target.value / 100);
  $('c_rev2').oninput = (e) => M.send('reverb2', 1, e.target.value / 100);
  $('c_cam').oninput = (e) => M.send('level', 1, Math.pow(e.target.value / 100, 2));
  $('c_oct').onchange = (e) => { M.send('oct', 0, +e.target.value); M.send('oct', 1, +e.target.value); };
  $('c_les').onchange = (e) => M.send('leslie', +e.target.value);
  /* o pacote de instalacao: a variante do firmware que os timbres pedem (com ou sem a peca do Rhodes e a do orgao)
   * e o banco colado depois dela; fwpkg.js monta no mesmo formato da fm1-base */
  const pega = async (f) => { const r = await fetch('fw/' + f + '?v=1284'); if (!r.ok) throw new Error('não achei fw/' + f); return new Uint8Array(await r.arrayBuffer()); };
  const variante = () => { const r = pads.some((t) => t && t.type === B.T.RHODES), o = pads.some((t) => t && t.type === B.T.ORGAN); return r && o ? 'completo' : r ? 'sem-orgao' : o ? 'sem-rhodes' : 'basico'; };
  async function pacote() {
    const v = variante();
    const md = MD();
    const [fw, ota, uboot, cfgTool, eq] = await Promise.all([md.dir + v + '.bin', md.dir + 'ota.bin', 'uboot.boot', 'cfg_tool.bin', 'eq_cfg_hw.bin'].map(pega));
    return { v, md, pkg: FwPkg.build(fw, B.buildBank(pads, ctl, cores), ota, { uboot, cfgTool, eq }, md.prod, md.board) };
  }
  /* instalar pelo navegador: o mesmo pacote, mandado ao teclado pelo protocolo de atualizacao por USB-MIDI da
   * fm1-base (fm1ota.js, MPL-2.0, sem mudanca). O teclado pede os pedacos do arquivo e o site responde. */
  let gravando = false;
  window.addEventListener('beforeunload', (e) => { if (gravando) { e.preventDefault(); e.returnValue = 'A instalação está em andamento.'; } });
  const ERRO = {
    notfound: 'Não achei o teclado. Confira o cabo USB e feche outros programas que usem o teclado (DAW, M-Flasher, outra aba).',
    model: 'O aparelho ligado não é o modelo escolhido em "Meu teclado". Escolha o modelo certo e tente de novo.',
    open: 'Este aparelho está com um firmware que não aceita esta instalação. O Stage 37 é só para o SMK-37 Pro, o SMK-37 Elite, o MKE-P37 e o FM-1. Se for o FM-1, ponha o firmware oficial de volta primeiro.',
    stopped: 'O teclado parou de responder antes de gravar. Nada foi escrito. Tente de novo.',
    lost: 'O cabo foi desligado. Ligue de novo e clique em Instalar outra vez.',
    noloader: 'O modo de atualização não apareceu. Tire e ponha o cabo USB e clique em Instalar de novo: o teclado fica esperando.',
    noreturn: 'A gravação terminou, mas o teclado não voltou sozinho. Desligue e ligue o teclado.',
    badreq: 'O teclado pediu um pedaço que não existe no arquivo. Nada mais foi escrito; tente de novo.',
  };
  const barra = (v) => { $('instbar').value = v; $('enviobar').value = v; };
  async function instalar() {
    const st = (t) => { $('inststatus').textContent = t; $('enviotxt').textContent = t; $('envio').classList.add('on'); };
    const trava = (x) => { document.querySelectorAll('#instalar, .enviar').forEach((b) => { b.disabled = x; }); };
    if (gravando) return;
    if (!pads.some(Boolean)) { st('Ponha pelo menos um timbre em um pad, na aba Timbres.'); return; }
    if (B.sizeOf(pads) > bmax()) { st('Não cabe no teclado: tire ou diminua um timbre na aba Timbres.'); return; }
    if (!navigator.requestMIDIAccess) { st('Este navegador não fala com o teclado. Use o Chrome ou o Edge, no computador ou no Android. No iPhone, use a opção B em um computador.'); return; }
    let midi;
    try { midi = await navigator.requestMIDIAccess({ sysex: true }); } catch (e) { st('O navegador não deixou usar MIDI. Permita o MIDI nas configurações do site (cadeado ao lado do endereço) e clique de novo.'); return; }
    gravando = true; trava(true); barra(0);
    try {
      const { Updater } = await import('./fm1ota.js?v=1284');
      const up = new Updater(midi);
      {                                                                /* que teclado esta ligado: vai a versao dele */
        const visto = await up.find(() => true);
        if (visto) {
          visto.link.close();
          const nome = visto.id.model.replace(/^ota-/i, ''), k = Object.keys(MODELOS).find((x) => MODELOS[x].nome === nome);
          if (k && k !== modelo) { poeModelo(k); st('Achei um ' + nome + ' ligado: vou enviar a versão dele.'); await new Promise((r) => setTimeout(r, 1500)); }
          if (B.sizeOf(pads) > bmax()) { st('Estes timbres não cabem no ' + MD().nome + ': tire ou diminua um timbre na aba Timbres e envie de novo.'); gravando = false; trava(false); return; }
        }
      }
      const { pkg } = await pacote();
      const img = new Uint8Array(pkg.length - 20);                     /* o arquivo sem os 20 bytes de identidade */
      for (let i = 0; i < 20; i++) img.set(pkg.subarray(i * 0x30, i * 0x30 + 0x2F), i * 0x2F);
      img.set(pkg.subarray(20 * 0x30), 20 * 0x2F);
      const PROD = MD().prod, total = Math.ceil(img.length / 512);
      const step = (k, a) => {
        if (k === 'start') st('Teclado encontrado (' + a + '). Conferindo o arquivo…');
        if (k === 'verify') barra(Math.min(5, a / 15));
        if (k === 'loader') st('Entrando no modo de atualização…');
        if (k === 'write') { const p = Math.min(99, 5 + a / total * 94); barra(p); st('Gravando: ' + Math.round(p) + '%. Não mexa no cabo.'); }
        if (k === 'reboot') { barra(100); st('Gravado! Aguarde: o teclado está reiniciando sozinho (até 1 minuto). Não desligue.'); }
      };
      const ota = await up.find((id) => /^ota-/i.test(id.model));      /* ja estava em modo de atualizacao: continua */
      let ok = true;
      if (ota) { ota.link.close(); ok = await up.resume(img, step, PROD); } else await up.install(img, PROD, step);
      if (ok) { barra(100); st('Pronto! O teclado reiniciou com o Stage 37.'); enviou(); } else st(ERRO.stopped);
    } catch (e) {
      if (e && e.code === 'mismatch') { barra(100); st('Instalado. O teclado respondeu como ' + e.detail + '.'); enviou(); }
      else st((e && ERRO[e.code]) || ('Não deu certo: ' + (e && e.message)));
    }
    gravando = false; trava(false);
  }
  const enviou = () => { try { localStorage.setItem('stage37.enviado', JSON.stringify({ quando: Date.now(), cfg: JSON.stringify(cfgDe()) })); } catch (e) { /* */ } if (typeof noTeclado === 'function') noTeclado(); };
  $('instalar').onclick = instalar;
  $('enviofecha').onclick = () => { if (!gravando) $('envio').classList.remove('on'); };
  $('baixarfw').onclick = async () => {
    if (!pads.some(Boolean)) { msg('Ponha pelo menos um timbre em um pad.'); return; }
    if (B.sizeOf(pads) > bmax()) { msg('Não cabe no teclado: tire ou diminua um timbre até o medidor sair do vermelho.', 7000); return; }
    try {
      const { v, md, pkg } = await pacote();
      const nome = ($('cfgnome').value.trim() || 'meus timbres').replace(/[\\/:*?"<>|]/g, ' ');
      const a = document.createElement('a');
      a.href = URL.createObjectURL(new Blob([pkg], { type: 'application/octet-stream' }));
      a.download = 'stage37 v1.0 ' + md.nome + ' - ' + nome + '.fwsc';
      a.click();
      msg(`Firmware do ${md.nome} pronto (${Math.round(pkg.length / 1024)} KB, variante ${v}). Grave com o M-Flasher, depois do backup.`, 8000);
    } catch (e) {
      msg('Não consegui montar o firmware: ' + e.message, 9000);
    }
  };
  $('baixar').onclick = () => {
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([B.buildBank(pads, ctl, cores)], { type: 'application/octet-stream' }));
    a.download = 'stage37-banco.plb';
    a.click();
  };
  /* ---------------------------------------------------------------- configuracoes (arquivo .stage37) */
  /* um timbre da biblioteca vai so pelo nome; um importado (SF2, audio, DX7) leva os seus dados */
  const b64 = (u) => { let s = ''; for (let i = 0; i < u.length; i += 0x8000) s += String.fromCharCode.apply(null, u.subarray(i, i + 0x8000)); return btoa(s); };
  const ub64 = (s) => Uint8Array.from(atob(s), (c) => c.charCodeAt(0));
  const cfgDe = () => ({ stage37: 1, nome: $('cfgnome').value.trim(), sel, cam, ctl, cores: cores.slice(),
    pads: pads.map((t) => !t ? null : lib.includes(t) ? { id: t.id, cat: t.cat } : { name: t.name, sub: t.sub || '', cat: t.cat || '', type: t.type, icon: t.icon, fx: t.fx, b64: b64(t.data) }) });
  function cfgPara(o) {
    if (!o || o.stage37 !== 1 || !Array.isArray(o.pads) || o.pads.length !== 8) throw new Error('não é um arquivo de configuração do Stage 37');
    const falta = [];
    const novos = o.pads.map((p) => {
      if (!p) return null;
      if (p.id) { const t = lib.find((x) => x.id === p.id && x.cat === p.cat) || lib.find((x) => x.id === p.id); if (!t) falta.push(p.id); return t || null; }
      if (typeof p.b64 !== 'string' || !(p.type >= 0 && p.type <= 6)) throw new Error('timbre com dados inválidos');
      return { id: String(p.name), name: String(p.name).slice(0, 15), sub: String(p.sub || ''), cat: String(p.cat || ''), type: p.type, icon: p.icon | 0, fx: p.fx | 0, data: ub64(p.b64) };
    });
    novos.forEach((t, i) => { pads[i] = t; });
    sel = o.sel >= 0 && o.sel < 8 ? o.sel | 0 : 0;
    cam = o.cam >= 0 && o.cam < 8 && pads[o.cam] ? o.cam | 0 : -1;
    ctl = ctlDe(o.ctl);
    for (let i = 0; i < 8; i++) cores[i] = Array.isArray(o.cores) && o.cores[i] >= 0 && o.cores[i] < B.CORES.length ? o.cores[i] | 0 : 0;
    ouvindo = null;
    $('cfgnome').value = String(o.nome || '').slice(0, 40);
    tudo();
    if (typeof painelCtl === 'function') painelCtl();
    return falta;
  }
  /* o mapa do controlador vindo de um arquivo, conferido campo a campo (o que faltar fica no padrao) */
  function ctlDe(c) {
    const p = B.ctlPadrao();
    if (c && Array.isArray(c.knobs) && c.knobs.length === 8 && Array.isArray(c.faders) && c.faders.length === 4 && Array.isArray(c.pads) && c.pads.length === 16) {
      p.knobs = c.knobs.map((k) => ({ cc: k.cc & 127, ch: k.ch & 15 }));
      p.faders = c.faders.map((k) => ({ cc: k.cc & 127, ch: k.ch & 15 }));
      const b7 = (x) => (x >= 0 && x <= 127 ? x | 0 : -1);
      p.pads = c.pads.map((k) => ({ mode: k.mode >= 0 && k.mode <= 3 ? k.mode | 0 : 0, num: k.num & 127, ch: k.ch & 15, cor: k.cor >= 0 && k.cor < B.CORES.length ? k.cor | 0 : 0, msb: b7(k.msb), lsb: b7(k.lsb) }));
    }
    return p;
  }
  /* so o mapa do controlador, num arquivo proprio: um para cada teclado ou modulo que a pessoa controla */
  const baixa = (obj, arq) => { const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([JSON.stringify(obj)], { type: 'application/json' })); a.download = arq.replace(/[\\/:*?"<>|]/g, ' '); a.click(); };
  $('mapasalvar').onclick = () => {
    const nome = $('mapanome').value.trim() || 'meu mapa';
    baixa({ stage37mapa: 1, nome, ctl }, 'stage37 mapa - ' + nome + '.stage37');
    msg(`Mapa "${nome}" salvo na pasta de downloads.`, 5000);
  };
  $('mapaabrir').onclick = () => $('f_mapa').click();
  $('f_mapa').onchange = async (e) => {
    const f = e.target.files[0];
    e.target.value = '';
    if (!f) return;
    try {
      const o = JSON.parse(await f.text());
      if (!o || !o.ctl || !(o.stage37mapa === 1 || o.stage37 === 1)) throw new Error('não é um arquivo do Stage 37');
      ctl = ctlDe(o.ctl);
      $('mapanome').value = String(o.nome || '').slice(0, 40);
      painelCtl(); smk();
      msg(`Mapa "${$('mapanome').value || f.name}" aberto.` + (o.stage37 === 1 ? ' Peguei só o mapa do controlador desse arquivo; os timbres não mudaram.' : ''), 6000);
    } catch (err) {
      msg('Não consegui abrir esse arquivo: ' + err.message, 7000);
    }
  };
  $('cfgsalvar').onclick = () => {
    const nome = $('cfgnome').value.trim() || 'minha configuracao';
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([JSON.stringify(cfgDe())], { type: 'application/json' }));
    a.download = 'stage37 - ' + nome.replace(/[\\/:*?"<>|]/g, ' ') + '.stage37';
    a.click();
    msg(`Configuração "${nome}" salva na pasta de downloads.`, 5000);
  };
  $('cfgabrir').onclick = () => $('f_cfg').click();
  $('f_cfg').onchange = async (e) => {
    const f = e.target.files[0];
    e.target.value = '';
    if (!f) return;
    try {
      const falta = cfgPara(JSON.parse(await f.text()));
      const cabe = B.sizeOf(pads) <= bmax();
      msg(`Configuração "${$('cfgnome').value || f.name}" aberta.` + (falta.length ? ` Não achei na biblioteca: ${falta.join(', ')} (o pad ficou livre).` : '') + (cabe ? '' : ' Atenção: ela passa do espaço do teclado.'), 7000);
    } catch (err) {
      msg('Não consegui abrir esse arquivo: ' + err.message, 7000);
    }
  };
  function poeModelo(k) {
    if (!MODELOS[k]) return;
    modelo = k;
    try { localStorage.setItem('stage37.modelo', k); } catch (e) { /* */ }
    document.querySelectorAll('select.modelo').forEach((x) => { x.value = k; });
    document.querySelectorAll('.nm').forEach((x) => { x.textContent = MD().nome; });
    document.querySelectorAll('.nm0').forEach((x) => { x.textContent = MD().curto; });
    document.body.classList.toggle('fm1', k === 'fm1');
    document.querySelectorAll('.modelonota').forEach((x) => { x.textContent = k === 'fm1' ? 'FM-1: os 8 timbres ficam no botão SELECT (um de cada vez); a camada e o tom vêm do botão ALGORITHM e do PRESETS. Não existe modo controlador.' : ''; });
    desenha();
  }
  document.querySelectorAll('select.modelo').forEach((x) => { x.onchange = () => poeModelo(x.value); });
  poeModelo(modelo);
  window.Palco = { pads, lib, escolher, cfgDe, cfgPara, cores, ctlAtual: () => ctl, pacote, variante, modelo: () => modelo, poeModelo };
  teclado();
  if (navigator.permissions && navigator.requestMIDIAccess)        /* so conecta sozinho se a pessoa ja permitiu antes */
    navigator.permissions.query({ name: 'midi' }).then((r) => { if (r.state === 'granted') midi(); }, () => {});
  tudo();
  /* ---------------------------------------------------------------- lembrar
   * o navegador guarda o que esta montado (volta igual ao reabrir o site) e o que foi enviado ao teclado por ultimo */
  const LS = { cfg: 'stage37.cfg', env: 'stage37.enviado' };
  const semNome = (o) => JSON.stringify(Object.assign({}, o, { nome: '' }));
  let salvo = '';
  function lembra() {
    try { const j = JSON.stringify(cfgDe()); if (j !== salvo) { localStorage.setItem(LS.cfg, j); salvo = j; noTeclado(); } } catch (e) { /* cheio ou bloqueado: segue sem lembrar */ }
  }
  function noTeclado() {
    let t = 'O site ainda não enviou nada para o teclado por este navegador.';
    try {
      const e = JSON.parse(localStorage.getItem(LS.env) || 'null');
      if (e) {
        const d = new Date(e.quando), igual = semNome(JSON.parse(e.cfg)) === semNome(cfgDe());
        t = `Último envio ao teclado: ${d.toLocaleDateString('pt-BR')} às ${d.toLocaleTimeString('pt-BR', { hour: '2-digit', minute: '2-digit' })}. ` + (igual ? 'O que está na tela é o que está no teclado.' : 'Você mudou coisas depois disso: envie de novo para o teclado ficar igual à tela.');
      }
    } catch (e) { /* sem registro */ }
    document.querySelectorAll('.noteclado').forEach((x) => { x.textContent = t; });
  }
  try { const j = localStorage.getItem(LS.cfg); if (j) { cfgPara(JSON.parse(j)); salvo = j; } } catch (e) { /* registro velho ou quebrado: fica o padrao */ }
  noTeclado();
  setInterval(lembra, 1500);
  $('cfgzera').onclick = () => { if (confirm('Voltar os 8 pads, as cores e o mapa do controlador ao padrão de fábrica do site?')) { try { localStorage.removeItem(LS.cfg); } catch (e) { /* */ } location.reload(); } };
  document.querySelectorAll('.enviar').forEach((b) => { b.onclick = instalar; });
  /* ---------------------------------------------------------------- abas */
  const ABAS = ['inicio', 'timbres', 'controlador', 'instalar', 'manual', 'sobre'];
  function aba() {
    const n = ABAS.includes(location.hash.slice(1)) ? location.hash.slice(1) : 'inicio';
    document.querySelectorAll('[data-aba]').forEach((e) => e.classList.toggle('fora', !e.dataset.aba.split(' ').includes(n)));
    document.querySelectorAll('#abas a').forEach((a) => a.classList.toggle('on', a.getAttribute('href') === '#' + n));
    if ((n === 'timbres' || n === 'controlador') && modoCtl !== (n === 'controlador')) { modoCtl = n === 'controlador'; smk(); if (!modoCtl) tudo(); }
    window.scrollTo(0, 0);
  }
  window.addEventListener('hashchange', aba);
  aba();
})();
