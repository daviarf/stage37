# Stage 37: de quem é cada parte

O Stage 37 (antes chamado PALCO) é software livre sob a GNU General Public License, versão 3 (`GPL-3.0-only`, texto em `LICENSE`).
Pode usar, estudar, mudar e repassar. Quem passar adiante um firmware feito a partir dele entrega junto o
código-fonte completo, sob a mesma licença.

| Parte | Origem | Licença |
| --- | --- | --- |
| Órgão: `app/dsp/gpl/eng_organ_*`, `eng_rotary*` | OrganVave, de Guilherme Ruppert, com o gerador de rodas e a caixa rotativa do setBfree (Fredrik Kilander, Robin Gareus, Will Panther e outros) | GPL-3.0 (setBfree: GPL-2.0 ou posterior) |
| Piano elétrico: `app/dsp/gpl/frodhes/` | Frodhes, de Leonardo Mirabal (`rhodes.c` e as tabelas; única mudança: um `#ifndef` que deixa de fora o piano de palheta) | GPL-3.0-only |
| Sintetizador: `app/dsp/gpl/fmini.c`, `eng_fmini_filter.h` e os 200 timbres (`fmini.js`) | FMini-1, de Guilherme Ruppert | GPL-3.0-only |
| Funções de base do sintetizador (seno, saturação, ruído) | Felucca-Engines, de Leo Kuroshita (Hügelton Instruments) | MIT |
| Ambiência e shimmer: `app/dsp/ambi.c` | Reverb do Clouds, de Émilie Gillet (Mutable Instruments), na versão Oliverb do Parasites, de Matthias Puech; portado para C | MIT |
| Plataforma do teclado: `base/` | fm1-base e felucca-bsp | MPL-2.0 |
| Piano acústico (gravações) | Salamander Grand Piano, de Alexander Holm | CC BY 3.0 |
| Timbres gravados (`extras.js`): ENSEMBLE, STRINGS GRAV e STRINGS SLOW | Convertidos do GeneralUser GS v2.0.1, de S. Christian Collins | Licença do GeneralUser GS v2.0: uso livre, inclusive em programas, e pode ser modificado. O autor avisa que parte das amostras veio de outros bancos gratuitos e que não consegue garantir a origem de todas |
| Arquivos de partida do chip que vão dentro de cada pacote (`uboot.boot`, `cfg_tool.bin`, `eq_cfg_hw.bin`) | JieLi AC79 SDK, Copyright (c) JIELI (Zhuhai Jieli Technology Co., Ltd.) | Apache-2.0 |
| Letras da tela | Barlow Semi Condensed (The Barlow Project Authors) e Terminus (Dimitar Toshkov Zhekov) | SIL OFL 1.1 |
| O resto: motor, camadas, efeitos, telas, modo controlador, site | William Teclado (@williamteclado) | GPL-3.0-only |

As cópias dentro de `app/dsp/gpl/` mantêm os cabeçalhos de direitos autorais dos autores. Mudança feita no Stage 37 em 2026: em `eng_rotary.c`, as tabelas da caixa rotativa podem ficar na memória RAM (`ROT_RAM_SECT`), para o Leslie pesar menos no processador.
