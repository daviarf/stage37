# Stage 37 no M-VAVE FM-1 (nao testado em aparelho)

Port do Stage 37 para o FM-1. Os motores de som sao os mesmos; so os controles mudaram, porque o FM-1 nao tem pads,
faders nem rodas. As notas vem das 27 teclas do aparelho ou por MIDI (USB e a entrada de 3,5 mm), com velocidade,
pedal e rodas.

| Controle | O que faz |
| --- | --- |
| SELECT | timbre principal (os 8 do banco) |
| ALGORITHM | camada: desligada, depois cada timbre; passando do ultimo, desliga |
| PRESETS | tom (transpose, -12 a +12) |
| MASTER | volume geral |
| FX | troca a tela dos knobs: SOM / MIX |
| K1 a K4, pagina SOM | cutoff do timbre, cutoff da camada, release do piano, efeito |
| K1 a K4, pagina MIX | volume do timbre, volume da camada, reverb do timbre, reverb da camada |
| ENV | os knobs de efeito e a oitava passam a ajustar a camada (de novo: o timbre) |
| OCT- / OCT+ | oitava |
| NOTE REPEAT (LFO) | Leslie lento / rapido |
| SAVE | guarda os ajustes do timbre |
| EDIT (3 s) | o timbre volta ao padrao de fabrica |
| ARP | silencia as notas |
| HOME | carga do processador e notas soando |

Nao tem modo controlador (precisa de pads e faders). Compilacao: GitHub Actions, `.github/workflows/fm1.yml`
(`sim/compila_fm1.py --sem-rhodes`: sem o piano eletrico, para o firmware e o banco caberem nos 581 KB do FM-1).
Faca backup do FM-1 antes de instalar.
