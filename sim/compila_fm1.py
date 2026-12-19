# Compila o Stage 37 para o M-VAVE FM-1 no Linux (GitHub Actions). Uso: python3 sim/compila_fm1.py [--sem-rhodes] [--sem-orgao]
# Nao precisa do SDK AC79: os tres arquivos que o pacote pede ja vem em docs/fw (conferidos pelo hash na compilacao).
import os, shutil, sys
from pathlib import Path
RAIZ = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(RAIZ / "base" / "tools"))
import build

SDK = RAIZ / "app" / "build" / "sdk-stub" / "cpu" / "wl82" / "tools"
(SDK / "cfg").mkdir(parents=True, exist_ok=True)
for origem, destino in (("uboot.boot", "uboot.boot"), ("cfg_tool.bin", "cfg_tool.bin"), ("eq_cfg_hw.bin", "cfg/eq_cfg_hw.bin")):
    shutil.copy(RAIZ / "docs" / "fw" / origem, SDK / destino)
os.environ["AC79_SDK"] = str(RAIZ / "app" / "build" / "sdk-stub")

VAR = []
for flag, define in (("--sem-rhodes", "-DPK_NO_RHODES"), ("--sem-orgao", "-DPK_NO_ORGAN")):
    if flag in sys.argv:
        sys.argv.remove(flag)
        VAR.append(define)
_rc = build.read_conf
def read_conf(path):
    c = _rc(path)
    c["o2_cflags"] = list(c.get("o2_cflags", [])) + VAR
    return c
build.read_conf = read_conf
if "--sem-banco" in sys.argv:                 # o site cola o banco depois da imagem (pk_bank_ext)
    sys.argv.remove("--sem-banco")
    VAR.append("-DPK_BANK_EXT")
    _gen = build.generate
    def generate():
        _gen()
        (build.GEN / "banco_padrao.h").write_text("static const uint8_t BANCO_PADRAO[] __attribute__((aligned(4))) = {0, 0, 0, 0};\n")
    build.generate = generate
sys.argv = ["build.py", str(RAIZ / "app"), "--board", "fm1", "--release", "1.0-fm1", *sys.argv[1:]]
sys.exit(build.main())
