#!/bin/sh
# refaz tudo o que depende do motor: ferramentas de teste, banco padrao, motor do site
set -e
cd "$(dirname "$0")"
[ -f local.env ] && . ./local.env                 # opcional: STAGE37_SITE=pasta do site (padrao: docs)
S="${STAGE37_SITE:-docs}"
Z="venv/Scripts/python -m ziglang cc"
$Z -O2 -fno-sanitize=undefined -w -DPLAT_HOST -Ibase/include -Iapp/dsp -o sim/tocar.exe sim/tocar.c app/dsp/palco.c
$Z -target wasm32-freestanding -O2 -nostdlib -fno-builtin -Wl,--no-entry -Wl,--strip-all -DPLAT_HOST -Ibase/include -Iapp/dsp -o web/palco.wasm web/wasm.c app/dsp/palco.c
node -e "const fs=require('fs');fs.writeFileSync(process.argv[1]+'/motor_wasm.js','window.PALCO_WASM_B64=\"'+fs.readFileSync('web/palco.wasm').toString('base64')+'\";\n')" "$S"
venv/Scripts/python app/tools/piano_leve.py sim/piano.bin sim/piano_leve.bin
node app/tools/gera_banco.js "$S"
